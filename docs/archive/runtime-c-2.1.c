// HISTORICAL REFERENCE ONLY — retired in Born 2.2.0.
// This was the C runtime through Born 2.1.0. It is NOT compiled,
// NOT embedded, and NOT part of any build path. The runtime is now
// written in Born in runtime-born/ and compiled by the Born compiler
// itself (born emit-runtime). Kept only so the port can be audited
// against the original semantics.
//
// Born runtime library.
//
// This file is compiled ahead of time into position-independent x86-64
// machine code (one blob for Linux, one for Windows) and embedded into the
// Born compiler. When the compiler builds a Born program it places this
// machine code into the output executable and patches its relocations.
// Generated Born programs are native executables: no interpreter, no
// transpiled code, no C library dependency. The one exception is HTTPS
// on Linux, which uses the system OpenSSL (libssl.so.3) for TLS; on
// Windows HTTPS uses the operating system's WinHTTP. Programs that do
// not use net carry no such dependency.
//
// Value model shared with the compiler:
//   int / bool   64-bit integer in a register or slot
//   float        IEEE-754 double bits in a 64-bit slot
//   str          pointer to Str { i64 len; char bytes[len]; char nul; }
//   list         pointer to List { i64 len; i64 cap; u64* elems; }
//   record       pointer to a block of 64-bit fields
//   map str T    pointer to Map { len; cap; entries; slots; ... }
//
// Memory is arena allocated: one large region obtained from the OS at
// startup, bump allocated, never individually freed. Born has no garbage
// collector by design.

typedef long long i64;
typedef unsigned long long u64;
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;

typedef struct { i64 len; char bytes[1]; } Str;
typedef struct { i64 len; i64 cap; u64* elems; } List;

// ---------------------------------------------------------------- utilities

void* memcpy(void* dst, const void* src, u64 n) {
  u8* d = (u8*)dst; const u8* s = (const u8*)src;
  for (u64 i = 0; i < n; i++) d[i] = s[i];
  return dst;
}
void* memset(void* dst, int v, u64 n) {
  u8* d = (u8*)dst;
  for (u64 i = 0; i < n; i++) d[i] = (u8)v;
  return dst;
}
static u64 cstr_len(const char* s) { u64 n = 0; while (s[n]) n++; return n; }
static int bytes_eq(const char* a, const char* b, u64 n) {
  for (u64 i = 0; i < n; i++) if (a[i] != b[i]) return 0;
  return 1;
}

// ---------------------------------------------------------------- platform

#ifdef _WIN32
typedef void* HANDLE;
typedef unsigned int DWORD;
typedef int BOOL;
#define WINAPI __stdcall
__declspec(dllimport) HANDLE WINAPI GetStdHandle(int n);
__declspec(dllimport) BOOL WINAPI WriteFile(HANDLE, const void*, DWORD, DWORD*, void*);
__declspec(dllimport) BOOL WINAPI ReadFile(HANDLE, void*, DWORD, DWORD*, void*);
__declspec(dllimport) void* WINAPI VirtualAlloc(void*, u64, DWORD, DWORD);
__declspec(dllimport) void WINAPI ExitProcess(unsigned int);
__declspec(dllimport) HANDLE WINAPI CreateFileA(const char*, DWORD, DWORD, void*, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL WINAPI CloseHandle(HANDLE);
__declspec(dllimport) DWORD WINAPI GetFileAttributesA(const char*);
__declspec(dllimport) BOOL WINAPI DeleteFileA(const char*);
__declspec(dllimport) HANDLE WINAPI FindFirstFileA(const char*, void*);
__declspec(dllimport) BOOL WINAPI FindNextFileA(HANDLE, void*);
__declspec(dllimport) BOOL WINAPI FindClose(HANDLE);
__declspec(dllimport) void WINAPI GetSystemTimeAsFileTime(void*);
__declspec(dllimport) u64 WINAPI GetTickCount64(void);
__declspec(dllimport) void WINAPI Sleep(DWORD);
__declspec(dllimport) DWORD WINAPI SetFilePointer(HANDLE, long, long*, DWORD);
__declspec(dllimport) void* WINAPI AddVectoredExceptionHandler(unsigned long, void*);
__declspec(dllimport) char* WINAPI GetCommandLineA(void);
__declspec(dllimport) char* WINAPI GetEnvironmentStringsA(void);
__declspec(dllimport) DWORD WINAPI GetCurrentDirectoryA(DWORD, char*);
__declspec(dllimport) BOOL WINAPI CreateDirectoryA(const char*, void*);
__declspec(dllimport) BOOL WINAPI SetFileAttributesA(const char*, DWORD);
__declspec(dllimport) BOOL WINAPI GetFileSizeEx(HANDLE, i64*);

static HANDLE g_stdout;
static HANDLE g_stdin;

static void plat_write(int fd, const char* buf, u64 len) {
  HANDLE h = fd == 1 ? g_stdout : GetStdHandle(-12);
  while (len > 0) {
    DWORD chunk = len > 0x40000000ULL ? 0x40000000U : (DWORD)len;
    DWORD written = 0;
    if (!WriteFile(h, buf, chunk, &written, 0) || written == 0) break;
    buf += written; len -= written;
  }
}
static i64 plat_read_stdin(char* buf, u64 cap) {
  DWORD got = 0;
  if (!ReadFile(g_stdin, buf, (DWORD)cap, &got, 0)) return -1;
  return (i64)got;
}
static void plat_exit(int code) { ExitProcess((unsigned int)code); }
static void* plat_arena(u64 size) {
  // MEM_COMMIT | MEM_RESERVE = 0x3000, PAGE_READWRITE = 0x04
  return VirtualAlloc(0, size, 0x3000, 0x04);
}
#else
static i64 sys6(i64 n, i64 a, i64 b, i64 c, i64 d, i64 e, i64 f) {
  i64 ret;
  register i64 r10 __asm__("r10") = d;
  register i64 r8 __asm__("r8") = e;
  register i64 r9 __asm__("r9") = f;
  __asm__ volatile("syscall" : "=a"(ret)
                   : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9)
                   : "rcx", "r11", "memory");
  return ret;
}
static void plat_write(int fd, const char* buf, u64 len) {
  while (len > 0) {
    i64 w = sys6(1, fd, (i64)buf, (i64)len, 0, 0, 0);
    if (w <= 0) break;
    buf += w; len -= (u64)w;
  }
}
static i64 plat_read_stdin(char* buf, u64 cap) {
  return sys6(0, 0, (i64)buf, (i64)cap, 0, 0, 0);
}
static void plat_exit(int code) { sys6(231, code, 0, 0, 0, 0, 0); }
static void* plat_arena(u64 size) {
  // mmap(NULL, size, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE, -1, 0)
  i64 r = sys6(9, 0, (i64)size, 3, 0x4022, -1, 0);
  if (r < 0 && r > -4096) return 0;
  return (void*)r;
}
#endif

// ---------------------------------------------------------------- arena

static u8* g_heap;
static u8* g_heap_end;

// ---------------------------------------------------------------- errors
//
// Born error handling: a try block registers a handler frame. Library
// failures (fs/net/json) and checked runtime errors (division by zero,
// index out of bounds) and the fail statement signal an error: inside a
// try block control jumps to its else block with the message; outside a
// try block library calls keep their historical sentinel return ("",
// false, 0) and record the message for lastError(), while fail and
// checked runtime errors print "runtime error: ..." and exit 1, as
// before. The handler frame saves the callee-saved registers and stack
// pointer at try entry; the compiler keeps locals of a function that
// contains try in stack slots, so unwinding is exact.

Str* rt_str_new(const char* bytes, i64 len);
void* rt_alloc(u64 size);
static Str* str_from_cstr(const char* c);

typedef struct TryFrame {
  struct TryFrame* prev;
  u64 rsp, rip, rbx, rbp, r12, r13, r14, r15;
} TryFrame;

__attribute__((visibility("hidden"))) void* g_born_try_top;
static Str* g_last_error;
static Str* g_oom_error;
static int g_suppress_error;

#ifdef _WIN32
#define TRY_ARG_REG "rcx"
#else
#define TRY_ARG_REG "rdi"
#endif

// Returns 0 on entry, 1 when an error unwinds to this frame.
__attribute__((naked)) i64 rt_try_enter(TryFrame* f) {
  __asm__ volatile(
      "mov g_born_try_top(%rip), %rax\n\t"
      "mov %rax, 0(%" TRY_ARG_REG ")\n\t"
      "mov %" TRY_ARG_REG ", g_born_try_top(%rip)\n\t"
      "lea 8(%rsp), %rax\n\t"
      "mov %rax, 8(%" TRY_ARG_REG ")\n\t"
      "mov (%rsp), %rax\n\t"
      "mov %rax, 16(%" TRY_ARG_REG ")\n\t"
      "mov %rbx, 24(%" TRY_ARG_REG ")\n\t"
      "mov %rbp, 32(%" TRY_ARG_REG ")\n\t"
      "mov %r12, 40(%" TRY_ARG_REG ")\n\t"
      "mov %r13, 48(%" TRY_ARG_REG ")\n\t"
      "mov %r14, 56(%" TRY_ARG_REG ")\n\t"
      "mov %r15, 64(%" TRY_ARG_REG ")\n\t"
      "xor %eax, %eax\n\t"
      "ret\n\t");
}

void rt_try_pop(void) {
  TryFrame* f = (TryFrame*)g_born_try_top;
  if (f) g_born_try_top = f->prev;
}

__attribute__((noreturn)) static void throw_to(TryFrame* f) {
  g_born_try_top = f->prev;
#ifdef _WIN32
  register TryFrame* fr __asm__("rcx") = f;
#else
  register TryFrame* fr __asm__("rdi") = f;
#endif
  __asm__ volatile(
      "mov 24(%%" TRY_ARG_REG "), %%rbx\n\t"
      "mov 32(%%" TRY_ARG_REG "), %%rbp\n\t"
      "mov 40(%%" TRY_ARG_REG "), %%r12\n\t"
      "mov 48(%%" TRY_ARG_REG "), %%r13\n\t"
      "mov 56(%%" TRY_ARG_REG "), %%r14\n\t"
      "mov 64(%%" TRY_ARG_REG "), %%r15\n\t"
      "mov 8(%%" TRY_ARG_REG "), %%rsp\n\t"
      "sub $8, %%rsp\n\t"
      "mov 16(%%" TRY_ARG_REG "), %%rax\n\t"
      "mov %%rax, (%%rsp)\n\t"
      "mov $1, %%eax\n\t"
      "ret\n\t"
      :
      : "r"(fr)
      : "memory");
  __builtin_unreachable();
}

static void print_runtime_error(Str* msg) {
  plat_write(2, "runtime error: ", 15);
  plat_write(2, msg->bytes, (u64)msg->len);
  plat_write(2, "\n", 1);
  plat_exit(1);
}

// Library failure: record it; unwind if a try handler is active.
static void signal_error(Str* msg) {
  if (g_suppress_error) return;
  g_last_error = msg;
  if (g_born_try_top) throw_to((TryFrame*)g_born_try_top);
}
static Str* err_detail(const char* prefix, Str* detail) {
  u64 pl = cstr_len(prefix);
  Str* s = (Str*)rt_alloc(8 + pl + (u64)detail->len + 2);
  s->len = (i64)(pl + (u64)detail->len);
  memcpy(s->bytes, prefix, pl);
  memcpy(s->bytes + pl, detail->bytes, (u64)detail->len);
  s->bytes[s->len] = 0;
  return s;
}
static Str* err_detail_c(const char* prefix, const char* detail) {
  Str tmp; tmp.len = (i64)cstr_len(detail);
  // err_detail only reads len/bytes; build a view without a header copy.
  u64 pl = cstr_len(prefix);
  Str* s = (Str*)rt_alloc(8 + pl + (u64)tmp.len + 2);
  s->len = (i64)(pl + (u64)tmp.len);
  memcpy(s->bytes, prefix, pl);
  memcpy(s->bytes + pl, detail, (u64)tmp.len);
  s->bytes[s->len] = 0;
  return s;
}
static Str* err_quoted(const char* prefix, Str* detail) {
  Str* base = err_detail(prefix, detail);
  Str* s = (Str*)rt_alloc(8 + (u64)base->len + 2);
  s->len = base->len + 1;
  memcpy(s->bytes, base->bytes, (u64)base->len);
  s->bytes[base->len] = '\'';
  s->bytes[s->len] = 0;
  return s;
}
static void clear_error(void) { g_last_error = 0; }
i64 rt_time_millis(void);
// A Born str may contain embedded NUL bytes; OS path/URL APIs take
// NUL-terminated strings, so such values must be rejected rather than
// silently truncated at the NUL.
static int str_has_nul(Str* s) {
  return s->len < 0 || cstr_len(s->bytes) != (u64)s->len;
}

Str* rt_last_error(void) {
  return g_last_error ? g_last_error : rt_str_new("", 0);
}
void rt_clear_error(void) { g_last_error = 0; }

// fail "message" statement.
void rt_fail(Str* msg) {
  g_last_error = msg;
  if (g_born_try_top && !g_suppress_error)
    throw_to((TryFrame*)g_born_try_top);
  print_runtime_error(msg);
}

void rt_error(const char* msg) {
  if (g_born_try_top && !g_suppress_error) {
    g_last_error = str_from_cstr(msg);
    throw_to((TryFrame*)g_born_try_top);
  }
  plat_write(2, "runtime error: ", 15);
  plat_write(2, msg, cstr_len(msg));
  plat_write(2, "\n", 1);
  plat_exit(1);
}

// ---- stack overflow guard ----
// Deep non-tail recursion would otherwise segfault. Convert a fault
// that is clearly a stack overflow into a clean runtime error.
// Installed from rt_init, which every program runs, so the handler
// chunk is always included.
#ifdef _WIN32
// EXCEPTION_POINTERS { EXCEPTION_RECORD* record; CONTEXT* ctx; };
// EXCEPTION_RECORD starts with DWORD ExceptionCode. Keep this handler
// tiny: it runs on the exhausted stack.
static long stack_overflow_handler(void* info) {
  void** ptrs = (void**)info;
  DWORD code = *(DWORD*)ptrs[0];
  if (code != 0xC00000FDU) return 0; // EXCEPTION_CONTINUE_SEARCH
  const char* msg = "runtime error: stack overflow\n";
  DWORD written = 0;
  WriteFile(GetStdHandle(-12), msg, 30, &written, 0);
  ExitProcess(1);
  return 0;
}
static void install_stack_guard(void) {
  AddVectoredExceptionHandler(1, (void*)stack_overflow_handler);
}
#else
__attribute__((naked)) static void sig_restorer(void) {
  __asm__ volatile("mov $15, %rax\n\tsyscall\n\t"); // rt_sigreturn
}
static void segv_handler(int sig, void* info, void* uctx) {
  (void)sig;
  // siginfo_t: si_code at +8, si_addr at +16.
  int si_code = *(int*)((char*)info + 8);
  u64 addr = *(u64*)((char*)info + 16);
  // ucontext_t: uc_mcontext at +40; gregs[] RSP is index 15 (+120).
  u64 rsp = *(u64*)((char*)uctx + 40 + 120);
  u64 diff = addr >= rsp ? addr - rsp : rsp - addr;
  // SEGV_MAPERR=1, SEGV_ACCERR=2. A stack-overflow fault lands at or
  // just below the current stack pointer; anything far from rsp is a
  // genuine bad access and must keep the default crash behavior.
  if ((si_code == 1 || si_code == 2) && diff < 4ULL * 1024 * 1024) {
    plat_write(2, "runtime error: stack overflow\n", 30);
    plat_exit(1);
  }
  // Restore the default handler and return: the faulting instruction
  // re-executes and the process dies with SIGSEGV as usual.
  struct { void* handler; u64 flags; void* restorer; u64 mask; } act;
  act.handler = 0; act.flags = 0; act.restorer = 0; act.mask = 0;
  sys6(13, 11, (i64)&act, 0, 8, 0, 0); // rt_sigaction(SIGSEGV, ...)
}
static void install_stack_guard(void) {
  // Alternate signal stack so the handler can run when the main stack
  // is exhausted. mmap'd separately; not part of the arena.
  void* alt = plat_arena(65536);
  if (!alt) return;
  struct { void* sp; int flags; u64 size; } ss;
  ss.sp = alt; ss.flags = 0; ss.size = 65536;
  if (sys6(131, (i64)&ss, 0, 0, 0, 0, 0) != 0) return; // sigaltstack
  struct { void* handler; u64 flags; void* restorer; u64 mask; } act;
  act.handler = (void*)segv_handler;
  // SA_SIGINFO=4 | SA_RESTORER=0x04000000 | SA_ONSTACK=0x08000000
  act.flags = 4 | 0x04000000ULL | 0x08000000ULL;
  act.restorer = (void*)sig_restorer;
  act.mask = 0;
  sys6(13, 11, (i64)&act, 0, 8, 0, 0); // rt_sigaction(SIGSEGV, ...)
}
#endif

static void* g_initial_stack;  // Linux: argc/argv/envp; for os.args/os.env
void rt_init(void* initial_stack) {
  g_initial_stack = initial_stack;
#ifdef _WIN32
  g_stdout = GetStdHandle(-11);
  g_stdin = GetStdHandle(-10);
#endif
  install_stack_guard();
  u64 size = 512ULL * 1024 * 1024;
  g_heap = (u8*)plat_arena(size);
  if (!g_heap) { plat_write(2, "runtime error: cannot allocate memory\n", 38); plat_exit(1); }
  g_heap_end = g_heap + size;
  g_oom_error = str_from_cstr("out of memory");
}

__attribute__((noreturn)) static void oom_throw(void) {
  if (g_born_try_top && !g_suppress_error) {
    g_last_error = g_oom_error;
    throw_to((TryFrame*)g_born_try_top);
  }
  rt_error("out of memory");
  __builtin_unreachable();
}

void* rt_alloc(u64 size) {
  // Subtraction-form guard before rounding, so a huge size cannot wrap
  // past the arena end check.
  u64 remaining = (u64)(g_heap_end - g_heap);
  if (size > remaining) oom_throw();
  size = (size + 15) & ~15ULL;
  if (size == 0) size = 16;
  if (size > remaining) oom_throw();
  u8* p = g_heap;
  g_heap = p + size;
  return p;
}
// True if rt_alloc(size) would run out of arena. Lets callers close
// file descriptors / sockets before unwinding on OOM.
static int alloc_would_oom(u64 size) {
  u64 remaining = (u64)(g_heap_end - g_heap);
  if (size > remaining) return 1;
  u64 rounded = (size + 15) & ~15ULL;
  if (rounded == 0) rounded = 16;
  return rounded > remaining;
}

// ---------------------------------------------------------------- strings

Str* rt_str_new(const char* bytes, i64 len) {
  Str* s = (Str*)rt_alloc(8 + (u64)len + 1);
  s->len = len;
  memcpy(s->bytes, bytes, (u64)len);
  s->bytes[len] = 0;
  return s;
}
static Str* str_from_cstr(const char* c) { return rt_str_new(c, (i64)cstr_len(c)); }

Str* rt_str_concat(Str* a, Str* b) {
  Str* s = (Str*)rt_alloc(8 + (u64)(a->len + b->len) + 1);
  s->len = a->len + b->len;
  memcpy(s->bytes, a->bytes, (u64)a->len);
  memcpy(s->bytes + a->len, b->bytes, (u64)b->len);
  s->bytes[s->len] = 0;
  return s;
}

i64 rt_str_cmp(Str* a, Str* b) {
  i64 n = a->len < b->len ? a->len : b->len;
  for (i64 i = 0; i < n; i++) {
    unsigned char ca = (unsigned char)a->bytes[i];
    unsigned char cb = (unsigned char)b->bytes[i];
    if (ca != cb) return ca < cb ? -1 : 1;
  }
  if (a->len == b->len) return 0;
  return a->len < b->len ? -1 : 1;
}

Str* rt_str_index(Str* s, i64 i) {
  if (i < 0 || i >= s->len) rt_error("string index out of bounds");
  return rt_str_new(s->bytes + i, 1);
}

// Format an integer into buf (at least 32 bytes). Returns length.
static i64 fmt_int(char* buf, i64 v) {
  char tmp[32]; i64 n = 0; int neg = 0;
  u64 u;
  if (v < 0) { neg = 1; u = (u64)(-(v + 1)) + 1; } else u = (u64)v;
  if (u == 0) tmp[n++] = '0';
  while (u > 0) { tmp[n++] = (char)('0' + (u % 10)); u /= 10; }
  i64 out = 0;
  if (neg) buf[out++] = '-';
  while (n > 0) buf[out++] = tmp[--n];
  buf[out] = 0;
  return out;
}

// Format a double. Plain decimal in [1e-4, 1e16), scientific outside.
// Up to 15 significant digits, trailing zeros trimmed.
static i64 fmt_float(char* buf, double v) {
  u64 bits; memcpy(&bits, &v, 8);
  int neg = (bits >> 63) != 0;
  u64 exp = (bits >> 52) & 0x7ff;
  u64 frac = bits & ((1ULL << 52) - 1);
  i64 out = 0;
  if (exp == 0x7ff) {
    const char* w = frac ? "nan" : (neg ? "-inf" : "inf");
    while (*w) buf[out++] = *w++;
    buf[out] = 0; return out;
  }
  if (v == 0.0) { buf[out++] = '0'; buf[out] = 0; return out; }
  if (neg) { buf[out++] = '-'; v = -v; }
  // Normalize to mantissa in [1,10) and decimal exponent.
  int e = 0;
  while (v >= 10.0) { v /= 10.0; e++; }
  while (v < 1.0) { v *= 10.0; e--; }
  // Extract 16 digits, round on the last.
  char dig[20]; int nd = 0;
  double m = v;
  for (int i = 0; i < 16; i++) {
    int d = (int)m;
    if (d > 9) d = 9;
    dig[nd++] = (char)('0' + d);
    m = (m - d) * 10.0;
  }
  if (dig[15] >= '5') {
    int i = 14;
    while (i >= 0 && dig[i] == '9') { dig[i] = '0'; i--; }
    if (i < 0) { dig[0] = '1'; e++; }
    else dig[i]++;
  }
  nd = 15;
  while (nd > 1 && dig[nd - 1] == '0') nd--;
  if (e >= -4 && e < 16) {
    if (e >= 0) {
      int intpart = e + 1;
      for (int i = 0; i < intpart; i++) buf[out++] = i < nd ? dig[i] : '0';
      if (nd > intpart) {
        buf[out++] = '.';
        for (int i = intpart; i < nd; i++) buf[out++] = dig[i];
      }
    } else {
      buf[out++] = '0'; buf[out++] = '.';
      for (int i = 0; i < -e - 1; i++) buf[out++] = '0';
      for (int i = 0; i < nd; i++) buf[out++] = dig[i];
    }
  } else {
    buf[out++] = dig[0];
    if (nd > 1) {
      buf[out++] = '.';
      for (int i = 1; i < nd; i++) buf[out++] = dig[i];
    }
    buf[out++] = 'e';
    if (e < 0) { buf[out++] = '-'; e = -e; } else buf[out++] = '+';
    if (e < 10) buf[out++] = '0';
    out += fmt_int(buf + out, e);
  }
  buf[out] = 0;
  return out;
}

Str* rt_int_str(i64 v) { char buf[40]; i64 n = fmt_int(buf, v); return rt_str_new(buf, n); }
Str* rt_float_str(double v) { char buf[64]; i64 n = fmt_float(buf, v); return rt_str_new(buf, n); }
Str* rt_bool_str(i64 v) { return str_from_cstr(v ? "true" : "false"); }

i64 rt_parse_int(Str* s) {
  i64 i = 0; int neg = 0;
  while (i < s->len && (s->bytes[i] == ' ' || s->bytes[i] == '\t')) i++;
  if (i < s->len && (s->bytes[i] == '-' || s->bytes[i] == '+')) { neg = s->bytes[i] == '-'; i++; }
  // Unsigned accumulation: overflow wraps modulo 2^64 (documented)
  // without signed-overflow undefined behavior.
  u64 v = 0; int any = 0;
  while (i < s->len && s->bytes[i] >= '0' && s->bytes[i] <= '9') {
    v = v * 10 + (u64)(s->bytes[i] - '0'); i++; any = 1;
  }
  if (!any) return 0;
  return neg ? (i64)(0 - v) : (i64)v;
}

double rt_parse_float(Str* s) {
  i64 i = 0; int neg = 0;
  while (i < s->len && (s->bytes[i] == ' ' || s->bytes[i] == '\t')) i++;
  if (i < s->len && (s->bytes[i] == '-' || s->bytes[i] == '+')) { neg = s->bytes[i] == '-'; i++; }
  double v = 0; int any = 0;
  while (i < s->len && s->bytes[i] >= '0' && s->bytes[i] <= '9') {
    v = v * 10 + (s->bytes[i] - '0'); i++; any = 1;
  }
  if (i < s->len && s->bytes[i] == '.') {
    i++; double scale = 0.1;
    while (i < s->len && s->bytes[i] >= '0' && s->bytes[i] <= '9') {
      v += (s->bytes[i] - '0') * scale; scale /= 10; i++; any = 1;
    }
  }
  if (!any) return 0.0;
  if (i < s->len && (s->bytes[i] == 'e' || s->bytes[i] == 'E')) {
    i++; int eneg = 0;
    if (i < s->len && (s->bytes[i] == '-' || s->bytes[i] == '+')) { eneg = s->bytes[i] == '-'; i++; }
    // Saturate the exponent: a huge exponent must not hang the loop
    // below (float("1e2147483647") used to take seconds). 700 steps
    // always saturate any finite double to inf or 0.
    int e = 0;
    while (i < s->len && s->bytes[i] >= '0' && s->bytes[i] <= '9') {
      if (e < 100000) e = e * 10 + (s->bytes[i] - '0');
      i++;
    }
    if (v == 0.0) return neg ? -0.0 : 0.0;
    if (e > 700) e = 700;
    while (e-- > 0) v = eneg ? v / 10 : v * 10;
  }
  return neg ? -v : v;
}

// ---------------------------------------------------------------- output/input

void rt_out_str(Str* s) { plat_write(1, s->bytes, (u64)s->len); plat_write(1, "\n", 1); }
void rt_out_int(i64 v) { char buf[40]; i64 n = fmt_int(buf, v); plat_write(1, buf, (u64)n); plat_write(1, "\n", 1); }
void rt_out_float(double v) { char buf[64]; i64 n = fmt_float(buf, v); plat_write(1, buf, (u64)n); plat_write(1, "\n", 1); }
void rt_out_bool(i64 v) { plat_write(1, v ? "true\n" : "false\n", v ? 5 : 6); }
void rt_out_nl(void) { plat_write(1, "\n", 1); }
void rt_write_str(Str* s) { plat_write(1, s->bytes, (u64)s->len); }

static char g_inbuf[8192];
static i64 g_inpos;
static i64 g_inlen;

Str* rt_ask(Str* prompt) {
  if (prompt) plat_write(1, prompt->bytes, (u64)prompt->len);
  u64 cap = 256, len = 0;
  char* buf = (char*)rt_alloc(cap);
  for (;;) {
    if (g_inpos >= g_inlen) {
      g_inlen = plat_read_stdin(g_inbuf, sizeof(g_inbuf));
      g_inpos = 0;
      if (g_inlen <= 0) break;
    }
    char c = g_inbuf[g_inpos++];
    if (c == '\n') break;
    if (len + 1 >= cap) {
      char* nb = (char*)rt_alloc(cap * 2);
      memcpy(nb, buf, len); buf = nb; cap *= 2;
    }
    buf[len++] = c;
  }
  if (len > 0 && buf[len - 1] == '\r') len--;
  return rt_str_new(buf, (i64)len);
}

// ---------------------------------------------------------------- lists

List* rt_list_new(i64 cap) {
  List* l = (List*)rt_alloc(sizeof(List));
  if (cap < 4) cap = 4;
  l->len = 0; l->cap = cap;
  l->elems = (u64*)rt_alloc((u64)cap * 8);
  return l;
}
void rt_list_push(List* l, u64 v) {
  if (l->len >= l->cap) {
    i64 ncap = l->cap * 2;
    // Arena-extend: if the elements block is the most recent arena
    // allocation, grow it in place instead of allocating a new
    // block and copying. This removes the O(n) total copying and
    // halves arena use for a list grown by pushes.
    u64 old_bytes = ((u64)l->cap * 8 + 15) & ~15ULL;
    u64 new_bytes = ((u64)ncap * 8 + 15) & ~15ULL;
    if ((u8*)l->elems + old_bytes == g_heap &&
        new_bytes - old_bytes <= (u64)(g_heap_end - g_heap)) {
      g_heap += new_bytes - old_bytes;
      l->cap = ncap;
    } else {
      u64* ne = (u64*)rt_alloc((u64)ncap * 8);
      memcpy(ne, l->elems, (u64)l->len * 8);
      l->elems = ne; l->cap = ncap;
    }
  }
  l->elems[l->len++] = v;
}

// ---------------------------------------------------------------- str tools
// Byte-string semantics: every operation works on bytes. upper/lower and
// trim treat only ASCII letters / ASCII whitespace specially; bytes of
// UTF-8 text pass through unchanged (split/replace/contains can match
// UTF-8 byte sequences exactly).

static int is_space_byte(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}
Str* rt_str_trim(Str* s) {
  i64 a = 0, b = s->len;
  while (a < b && is_space_byte(s->bytes[a])) a++;
  while (b > a && is_space_byte(s->bytes[b - 1])) b--;
  Str* out = rt_str_new(s->bytes + a, b - a);
  clear_error();
  return out;
}
static Str* str_case(Str* s, int upper) {
  Str* out = (Str*)rt_alloc(8 + (u64)s->len + 1);
  out->len = s->len;
  for (i64 i = 0; i < s->len; i++) {
    char c = s->bytes[i];
    if (upper && c >= 'a' && c <= 'z') c = (char)(c - 32);
    if (!upper && c >= 'A' && c <= 'Z') c = (char)(c + 32);
    out->bytes[i] = c;
  }
  out->bytes[s->len] = 0;
  return out;
}
Str* rt_str_upper(Str* s) { Str* o = str_case(s, 1); clear_error(); return o; }
Str* rt_str_lower(Str* s) { Str* o = str_case(s, 0); clear_error(); return o; }
i64 rt_str_contains(Str* s, Str* sub) {
  clear_error();
  if (sub->len == 0) return 1;
  if (sub->len > s->len) return 0;
  for (i64 i = 0; i + sub->len <= s->len; i++)
    if (bytes_eq(s->bytes + i, sub->bytes, (u64)sub->len)) return 1;
  return 0;
}
i64 rt_str_starts_with(Str* s, Str* pre) {
  clear_error();
  if (pre->len > s->len) return 0;
  return bytes_eq(s->bytes, pre->bytes, (u64)pre->len);
}
i64 rt_str_ends_with(Str* s, Str* suf) {
  clear_error();
  if (suf->len > s->len) return 0;
  return bytes_eq(s->bytes + s->len - suf->len, suf->bytes, (u64)suf->len);
}
List* rt_str_split(Str* s, Str* sep) {
  List* out = rt_list_new(8);
  if (sep->len == 0) {
    for (i64 i = 0; i < s->len; i++)
      rt_list_push(out, (u64)rt_str_new(s->bytes + i, 1));
    clear_error();
    return out;
  }
  i64 start = 0;
  for (i64 i = 0; i + sep->len <= s->len;) {
    if (bytes_eq(s->bytes + i, sep->bytes, (u64)sep->len)) {
      rt_list_push(out, (u64)rt_str_new(s->bytes + start, i - start));
      i += sep->len;
      start = i;
    } else i++;
  }
  rt_list_push(out, (u64)rt_str_new(s->bytes + start, s->len - start));
  clear_error();
  return out;
}
Str* rt_str_replace(Str* s, Str* from, Str* to) {
  if (from->len == 0) { Str* o = rt_str_new(s->bytes, s->len); clear_error(); return o; }
  // Count matches, then build the result in one allocation.
  i64 matches = 0;
  for (i64 i = 0; i + from->len <= s->len;) {
    if (bytes_eq(s->bytes + i, from->bytes, (u64)from->len)) {
      matches++; i += from->len;
    } else i++;
  }
  if (matches == 0) { Str* o = rt_str_new(s->bytes, s->len); clear_error(); return o; }
  i64 nlen = s->len + matches * (to->len - from->len);
  Str* out = (Str*)rt_alloc(8 + (u64)nlen + 1);
  out->len = nlen;
  i64 o = 0;
  for (i64 i = 0; i < s->len;) {
    if (i + from->len <= s->len &&
        bytes_eq(s->bytes + i, from->bytes, (u64)from->len)) {
      memcpy(out->bytes + o, to->bytes, (u64)to->len);
      o += to->len; i += from->len;
    } else out->bytes[o++] = s->bytes[i++];
  }
  out->bytes[nlen] = 0;
  clear_error();
  return out;
}
Str* rt_str_join(List* parts, Str* sep) {
  i64 total = 0;
  for (i64 i = 0; i < parts->len; i++) {
    if (i > 0) total += sep->len;
    total += ((Str*)parts->elems[i])->len;
  }
  Str* out = (Str*)rt_alloc(8 + (u64)total + 1);
  out->len = total;
  i64 o = 0;
  for (i64 i = 0; i < parts->len; i++) {
    if (i > 0) { memcpy(out->bytes + o, sep->bytes, (u64)sep->len); o += sep->len; }
    Str* part = (Str*)parts->elems[i];
    memcpy(out->bytes + o, part->bytes, (u64)part->len);
    o += part->len;
  }
  out->bytes[total] = 0;
  clear_error();
  return out;
}

// ---------------------------------------------------------------- math

double rt_pow(double x, double y) {
  clear_error();
  if (y == 0) return 1.0;
  if (x == 0) return y > 0 ? 0.0 : 1.0 / 0.0;
  int neg = 0;
  if (x < 0) {
    // Only integer exponents are real for negative bases.
    i64 iy = (i64)y;
    if ((double)iy != y) { u64 nan = 0x7ff8000000000000ULL; double d; memcpy(&d, &nan, 8); return d; }
    neg = (iy & 1) != 0;
    x = -x;
  }
  double r;
  // r = 2^(y*log2(x)) via x87.
  __asm__ volatile(
    "fldl %2\n\t"          // y
    "fldl %1\n\t"          // x, y
    "fyl2x\n\t"           // t = y*log2(x)
    "fld %%st(0)\n\t"     // t, t
    "frndint\n\t"         // round(t), t
    "fxch\n\t"            // t, round(t)
    "fsub %%st(1)\n\t"    // frac, round(t)
    "f2xm1\n\t"           // 2^frac-1, round(t)
    "fld1\n\t"
    "faddp\n\t"           // 2^frac, round(t)
    "fscale\n\t"          // result, round(t)
    "fstp %%st(1)\n\t"
    "fstpl %0\n\t"
    : "=m"(r) : "m"(x), "m"(y) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
  return neg ? -r : r;
}
double rt_sin(double x) {
  clear_error();
  double r;
  __asm__ volatile("fldl %1\n\tfsin\n\tfstpl %0" : "=m"(r) : "m"(x) : "st", "st(1)");
  return r;
}
double rt_cos(double x) {
  clear_error();
  double r;
  __asm__ volatile("fldl %1\n\tfcos\n\tfstpl %0" : "=m"(r) : "m"(x) : "st", "st(1)");
  return r;
}

// ---------------------------------------------------------------- time

#ifdef _WIN32
i64 rt_time_now(void) {
  clear_error();
  u64 ft = 0;
  GetSystemTimeAsFileTime(&ft);
  // FILETIME: 100ns ticks since 1601-01-01.
  return (i64)(ft / 10000000ULL) - 11644473600LL;
}
i64 rt_time_millis(void) { clear_error(); return (i64)GetTickCount64(); }
void rt_time_sleep(i64 ms) { clear_error(); if (ms > 0) Sleep((DWORD)ms); }
#else
i64 rt_time_now(void) {
  clear_error();
  i64 ts[2] = {0, 0};
  sys6(228, 0, (i64)ts, 0, 0, 0, 0); // clock_gettime(CLOCK_REALTIME)
  return ts[0];
}
i64 rt_time_millis(void) {
  clear_error();
  i64 ts[2] = {0, 0};
  sys6(228, 1, (i64)ts, 0, 0, 0, 0); // CLOCK_MONOTONIC
  return ts[0] * 1000 + ts[1] / 1000000;
}
void rt_time_sleep(i64 ms) {
  clear_error();
  if (ms <= 0) return;
  i64 ts[2] = {ms / 1000, (ms % 1000) * 1000000};
  sys6(35, (i64)ts, 0, 0, 0, 0, 0); // nanosleep
}
#endif

Str* rt_time_date(void) {
  clear_error();
  i64 days = rt_time_now() / 86400;
  // Civil-from-days algorithm (Howard Hinnant), UTC.
  i64 z = days + 719468;
  i64 era = (z >= 0 ? z : z - 146096) / 146097;
  i64 doe = z - era * 146097;
  i64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  i64 y = yoe + era * 400;
  i64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  i64 mp = (5 * doy + 2) / 153;
  i64 d = doy - (153 * mp + 2) / 5 + 1;
  i64 m = mp + (mp < 10 ? 3 : -9);
  y += (m <= 2);
  char buf[32]; i64 n = 0;
  char ybuf[24]; i64 yn = fmt_int(ybuf, y);
  for (i64 i = yn; i < 4; i++) buf[n++] = '0';
  memcpy(buf + n, ybuf, (u64)yn); n += yn;
  buf[n++] = '-';
  buf[n++] = (char)('0' + m / 10); buf[n++] = (char)('0' + m % 10);
  buf[n++] = '-';
  buf[n++] = (char)('0' + d / 10); buf[n++] = (char)('0' + d % 10);
  return rt_str_new(buf, n);
}

// ---------------------------------------------------------------- fs

#ifdef _WIN32
// WIN32_FIND_DATAA layout: DWORD attrs; FILETIME x3 (24 bytes); DWORD sizeHi, sizeLo;
// DWORD reserved0, reserved1; char fileName[260]; char altName[14];
typedef struct {
  DWORD attrs; u32 ft1[2]; u32 ft2[2]; u32 ft3[2];
  DWORD size_hi; DWORD size_lo; DWORD r0; DWORD r1;
  char name[260]; char alt[14];
} FindData;

Str* rt_fs_read(Str* path) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.read: invalid path (embedded NUL)"));
    return rt_str_new("", 0);
  }
  // GENERIC_READ=0x80000000, FILE_SHARE_READ=1, OPEN_EXISTING=3.
  // Opening a directory this way fails, which is the desired error.
  HANDLE h = CreateFileA(path->bytes, 0x80000000U, 1, 0, 3, 0x80, 0);
  if (h == (HANDLE)-1) {
    signal_error(err_quoted("fs.read: cannot open '", path));
    return rt_str_new("", 0);
  }
  u64 cap = 65536, len = 0;
  if (alloc_would_oom(cap)) { CloseHandle(h); oom_throw(); }
  char* buf = (char*)rt_alloc(cap);
  for (;;) {
    if (len + 32768 > cap) {
      if (alloc_would_oom(cap * 2)) { CloseHandle(h); oom_throw(); }
      char* nb = (char*)rt_alloc(cap * 2);
      memcpy(nb, buf, len); buf = nb; cap *= 2;
    }
    DWORD got = 0;
    if (!ReadFile(h, buf + len, 32768, &got, 0)) {
      // A read error is not EOF: report it instead of returning a
      // silently truncated/empty success.
      CloseHandle(h);
      signal_error(err_quoted("fs.read: cannot read '", path));
      return rt_str_new("", 0);
    }
    if (got == 0) break;
    len += got;
  }
  CloseHandle(h);
  clear_error();
  return rt_str_new(buf, (i64)len);
}
static i64 fs_write_mode(Str* path, Str* text, int append) {
  // GENERIC_WRITE=0x40000000, CREATE_ALWAYS=2, OPEN_ALWAYS=4
  HANDLE h = CreateFileA(path->bytes, 0x40000000U, 0, 0, append ? 4 : 2, 0x80, 0);
  if (h == (HANDLE)-1) return 0;
  if (append) SetFilePointer(h, 0, 0, 2); // FILE_END
  u64 len = (u64)text->len; const char* p = text->bytes;
  int ok = 1;
  while (len > 0) {
    DWORD chunk = len > 0x40000000ULL ? 0x40000000U : (DWORD)len;
    DWORD written = 0;
    if (!WriteFile(h, p, chunk, &written, 0) || written == 0) { ok = 0; break; }
    p += written; len -= written;
  }
  CloseHandle(h);
  return ok;
}
i64 rt_fs_write(Str* path, Str* text) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.write: invalid path (embedded NUL)"));
    return 0;
  }
  i64 ok = fs_write_mode(path, text, 0);
  if (ok) clear_error();
  else signal_error(err_quoted("fs.write: cannot write '", path));
  return ok;
}
i64 rt_fs_append(Str* path, Str* text) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.append: invalid path (embedded NUL)"));
    return 0;
  }
  i64 ok = fs_write_mode(path, text, 1);
  if (ok) clear_error();
  else signal_error(err_quoted("fs.append: cannot write '", path));
  return ok;
}
i64 rt_fs_exists(Str* path) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.exists: invalid path (embedded NUL)"));
    return 0;
  }
  // false is a successful answer, not a failure: it clears lastError.
  clear_error();
  return GetFileAttributesA(path->bytes) != 0xFFFFFFFFU;
}
i64 rt_fs_remove(Str* path) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.remove: invalid path (embedded NUL)"));
    return 0;
  }
  i64 ok = DeleteFileA(path->bytes) != 0;
  if (ok) clear_error();
  else signal_error(err_quoted("fs.remove: cannot remove '", path));
  return ok;
}
List* rt_fs_list(Str* dir) {
  if (str_has_nul(dir)) {
    signal_error(str_from_cstr("fs.list: invalid path (embedded NUL)"));
    return rt_list_new(4);
  }
  List* out = rt_list_new(16);
  // Build "dir\\*" pattern.
  u64 dlen = (u64)dir->len;
  char* pat = (char*)rt_alloc(dlen + 4);
  memcpy(pat, dir->bytes, dlen);
  u64 n = dlen;
  if (n > 0 && pat[n - 1] != '\\' && pat[n - 1] != '/') pat[n++] = '\\';
  pat[n++] = '*'; pat[n] = 0;
  FindData fd;
  HANDLE h = FindFirstFileA(pat, &fd);
  if (h == (HANDLE)-1) {
    // An empty directory also lands here on some Windows versions;
    // only signal when the directory itself does not exist.
    if (GetFileAttributesA(dir->bytes) == 0xFFFFFFFFU)
      signal_error(err_quoted("fs.list: cannot open directory '", dir));
    else clear_error();
    return out;
  }
  do {
    if (!(fd.name[0] == '.' && (fd.name[1] == 0 || (fd.name[1] == '.' && fd.name[2] == 0))))
      rt_list_push(out, (u64)str_from_cstr(fd.name));
  } while (FindNextFileA(h, &fd));
  FindClose(h);
  clear_error();
  return out;
}
#else
Str* rt_fs_read(Str* path) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.read: invalid path (embedded NUL)"));
    return rt_str_new("", 0);
  }
  i64 fd = sys6(2, (i64)path->bytes, 0, 0, 0, 0, 0); // open O_RDONLY
  if (fd < 0) {
    signal_error(err_quoted("fs.read: cannot open '", path));
    return rt_str_new("", 0);
  }
  u64 cap = 65536, len = 0;
  if (alloc_would_oom(cap)) { sys6(3, fd, 0, 0, 0, 0, 0); oom_throw(); }
  char* buf = (char*)rt_alloc(cap);
  for (;;) {
    if (len + 32768 > cap) {
      if (alloc_would_oom(cap * 2)) { sys6(3, fd, 0, 0, 0, 0, 0); oom_throw(); }
      char* nb = (char*)rt_alloc(cap * 2);
      memcpy(nb, buf, len); buf = nb; cap *= 2;
    }
    i64 got = sys6(0, fd, (i64)(buf + len), 32768, 0, 0, 0);
    if (got == -4) continue; // EINTR
    if (got < 0) {
      // Read error (e.g. EISDIR for a directory), not EOF: a directory
      // must be a catchable error, not a silent "" success.
      sys6(3, fd, 0, 0, 0, 0, 0);
      signal_error(err_quoted("fs.read: cannot read '", path));
      return rt_str_new("", 0);
    }
    if (got == 0) break;
    len += (u64)got;
  }
  sys6(3, fd, 0, 0, 0, 0, 0);
  clear_error();
  return rt_str_new(buf, (i64)len);
}
static i64 fs_write_mode(Str* path, Str* text, int append) {
  // O_WRONLY|O_CREAT|(O_TRUNC|O_APPEND) = 01|0100|(01000|02000), mode 0644
  i64 flags = 01 | 0100 | (append ? 02000 : 01000);
  i64 fd = sys6(2, (i64)path->bytes, flags, 0644, 0, 0, 0);
  if (fd < 0) return 0;
  u64 len = (u64)text->len; const char* p = text->bytes;
  int ok = 1;
  while (len > 0) {
    i64 w = sys6(1, fd, (i64)p, (i64)len, 0, 0, 0);
    if (w == -4) continue; // EINTR
    if (w <= 0) { ok = 0; break; }
    p += w; len -= (u64)w;
  }
  sys6(3, fd, 0, 0, 0, 0, 0);
  return ok;
}
i64 rt_fs_write(Str* path, Str* text) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.write: invalid path (embedded NUL)"));
    return 0;
  }
  i64 ok = fs_write_mode(path, text, 0);
  if (ok) clear_error();
  else signal_error(err_quoted("fs.write: cannot write '", path));
  return ok;
}
i64 rt_fs_append(Str* path, Str* text) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.append: invalid path (embedded NUL)"));
    return 0;
  }
  i64 ok = fs_write_mode(path, text, 1);
  if (ok) clear_error();
  else signal_error(err_quoted("fs.append: cannot write '", path));
  return ok;
}
i64 rt_fs_exists(Str* path) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.exists: invalid path (embedded NUL)"));
    return 0;
  }
  // false is a successful answer, not a failure: it clears lastError.
  clear_error();
  return sys6(21, (i64)path->bytes, 0, 0, 0, 0, 0) == 0; // access F_OK
}
i64 rt_fs_remove(Str* path) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.remove: invalid path (embedded NUL)"));
    return 0;
  }
  i64 ok = sys6(87, (i64)path->bytes, 0, 0, 0, 0, 0) == 0; // unlink
  if (ok) clear_error();
  else signal_error(err_quoted("fs.remove: cannot remove '", path));
  return ok;
}
List* rt_fs_list(Str* dir) {
  if (str_has_nul(dir)) {
    signal_error(str_from_cstr("fs.list: invalid path (embedded NUL)"));
    return rt_list_new(4);
  }
  List* out = rt_list_new(16);
  // open with O_RDONLY|O_DIRECTORY
  i64 fd = sys6(2, (i64)dir->bytes, 0200000, 0, 0, 0, 0);
  if (fd < 0) {
    signal_error(err_quoted("fs.list: cannot open directory '", dir));
    return out;
  }
  static char buf[32768];
  for (;;) {
    i64 n = sys6(217, fd, (i64)buf, sizeof(buf), 0, 0, 0); // getdents64
    if (n <= 0) break;
    i64 off = 0;
    while (off < n) {
      // struct linux_dirent64 { u64 ino; i64 off; u16 reclen; u8 type; char name[]; }
      if (off + 19 > n) break;
      u16 reclen; memcpy(&reclen, buf + off + 16, 2);
      // Guard against a malformed record looping forever or running
      // past the buffer; the kernel should never produce these.
      if (reclen < 20 || off + reclen > n) break;
      const char* name = buf + off + 19;
      u64 maxname = (u64)reclen - 19;
      u64 nlen = 0;
      while (nlen < maxname && name[nlen]) nlen++;
      if (nlen == maxname) break; // unterminated name
      if (!(name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0)))) {
        if (alloc_would_oom(65536)) { sys6(3, fd, 0, 0, 0, 0, 0); oom_throw(); }
        rt_list_push(out, (u64)rt_str_new(name, (i64)nlen));
      }
      off += reclen;
    }
  }
  sys6(3, fd, 0, 0, 0, 0, 0);
  clear_error();
  return out;
}
#endif


// ---------------------------------------------------------------- map
// map str T: hash table (open addressing) plus insertion-ordered
// entries, so keys() and for-over-map are deterministic: insertion
// order. Re-inserting an erased key puts it at the end. len is the
// first field, like str and list, so len(m) reads it directly.

typedef struct { Str* key; u64 val; int alive; } MapEntry;
typedef struct {
  i64 len; i64 cap; i64 entry_len; MapEntry* entries;
  i64* slots; i64 slot_cap; i64 slot_used;  // slot: 0 empty, -1 tombstone, else entry index + 1
} Map;

static u64 map_hash(Str* k) {  // FNV-1a
  u64 h = 1469598103934665603ULL;
  for (i64 i = 0; i < k->len; i++) {
    h ^= (u8)k->bytes[i];
    h *= 1099511628211ULL;
  }
  return h;
}
static int str_eq(Str* a, Str* b) {
  return a->len == b->len && bytes_eq(a->bytes, b->bytes, (u64)a->len);
}
// Slot index for key, or -1 when absent. When insert_at is given and
// the key is absent, *insert_at is where a new slot would go.
static i64 map_find(Map* m, Str* key, i64* insert_at) {
  u64 mask = (u64)m->slot_cap - 1;
  u64 i = map_hash(key) & mask;
  i64 first_tomb = -1;
  for (;;) {
    i64 slot = m->slots[i];
    if (slot == 0) {
      if (insert_at) *insert_at = first_tomb >= 0 ? first_tomb : (i64)i;
      return -1;
    }
    if (slot == -1) { if (first_tomb < 0) first_tomb = (i64)i; }
    else if (str_eq(m->entries[slot - 1].key, key)) return slot - 1;
    i = (i + 1) & mask;
  }
}
static void map_rehash(Map* m, i64 new_cap) {
  i64* slots = (i64*)rt_alloc((u64)new_cap * 8);
  for (i64 i = 0; i < new_cap; i++) slots[i] = 0;
  i64* old = m->slots;
  i64 old_cap = m->slot_cap;
  m->slots = slots; m->slot_cap = new_cap; m->slot_used = 0;
  (void)old; (void)old_cap;
  for (i64 e = 0; e < m->entry_len; e++) {
    if (!m->entries[e].alive) continue;
    i64 at;
    map_find(m, m->entries[e].key, &at);
    m->slots[at] = e + 1;
    m->slot_used++;
  }
}
Map* rt_map_new(void) {
  Map* m = (Map*)rt_alloc(sizeof(Map));
  m->len = 0; m->cap = 16; m->entry_len = 0;
  m->entries = (MapEntry*)rt_alloc((u64)m->cap * sizeof(MapEntry));
  for (i64 i = 0; i < m->cap; i++) { m->entries[i].key = 0; m->entries[i].alive = 0; }
  m->slot_cap = 32; m->slot_used = 0;
  m->slots = (i64*)rt_alloc((u64)m->slot_cap * 8);
  for (i64 i = 0; i < m->slot_cap; i++) m->slots[i] = 0;
  return m;
}
static i64 map_entry_count(Map* m) { return m->entry_len; }
void rt_map_set(Map* m, Str* key, u64 val) {
  i64 at;
  i64 found = map_find(m, key, &at);
  if (found >= 0) { m->entries[found].val = val; clear_error(); return; }
  if ((m->slot_used + 1) * 10 > m->slot_cap * 7) {
    map_rehash(m, m->slot_cap * 2);
    map_find(m, key, &at);
  }
  i64 n = map_entry_count(m);
  if (n >= m->cap) {
    i64 ncap = m->cap * 2;
    MapEntry* ne = (MapEntry*)rt_alloc((u64)ncap * sizeof(MapEntry));
    memcpy(ne, m->entries, (u64)m->cap * sizeof(MapEntry));
    for (i64 i = m->cap; i < ncap; i++) { ne[i].key = 0; ne[i].alive = 0; }
    m->entries = ne; m->cap = ncap;
  }
  // Copy the key: the caller's string may be a temporary, and map
  // identity must not depend on it staying alive unchanged.
  m->entries[n].key = rt_str_new(key->bytes, key->len);
  m->entries[n].val = val;
  m->entries[n].alive = 1;
  if (m->slots[at] == 0) m->slot_used++;
  m->slots[at] = n + 1;
  m->entry_len++;
  m->len++;
  clear_error();
}
u64 rt_map_get(Map* m, Str* key) {
  i64 found = map_find(m, key, 0);
  if (found < 0) {
    rt_fail(err_quoted("map key not found: '", key));
    return 0;
  }
  clear_error();
  return m->entries[found].val;
}
i64 rt_map_has(Map* m, Str* key) {
  clear_error();
  return map_find(m, key, 0) >= 0;
}
i64 rt_map_erase(Map* m, Str* key) {
  clear_error();
  u64 mask = (u64)m->slot_cap - 1;
  u64 i = map_hash(key) & mask;
  for (;;) {
    i64 slot = m->slots[i];
    if (slot == 0) return 0;
    if (slot > 0 && str_eq(m->entries[slot - 1].key, key)) {
      m->entries[slot - 1].alive = 0;
      m->slots[i] = -1;  // tombstone keeps probe chains intact
      m->len--;
      return 1;
    }
    i = (i + 1) & mask;
  }
}
List* rt_map_keys(Map* m) {
  List* out = rt_list_new(m->len > 4 ? m->len : 4);
  for (i64 e = 0; e < m->entry_len; e++)
    if (m->entries[e].alive) rt_list_push(out, (u64)m->entries[e].key);
  clear_error();
  return out;
}

// ---------------------------------------------------------------- sort
// Stable merge sort, in place. kind: 0 int/bool, 1 float, 2 str.
// Float NaN sorts last; -0.0 and 0.0 compare equal.

static int sort_cmp(u64 a, u64 b, i64 kind) {
  if (kind == 2) return (int)rt_str_cmp((Str*)a, (Str*)b);
  if (kind == 1) {
    double x, y;
    memcpy(&x, &a, 8); memcpy(&y, &b, 8);
    int xn = x != x, yn = y != y;
    if (xn || yn) return xn == yn ? 0 : xn ? 1 : -1;
    return x < y ? -1 : x > y ? 1 : 0;
  }
  return (i64)a < (i64)b ? -1 : (i64)a > (i64)b ? 1 : 0;
}
void rt_list_sort(List* l, i64 kind) {
  clear_error();
  i64 n = l->len;
  if (n < 2) return;
  u64* tmp = (u64*)rt_alloc((u64)n * 8);
  for (i64 width = 1; width < n; width *= 2) {
    for (i64 lo = 0; lo < n; lo += 2 * width) {
      i64 mid = lo + width < n ? lo + width : n;
      i64 hi = lo + 2 * width < n ? lo + 2 * width : n;
      i64 i = lo, j = mid, k = lo;
      while (i < mid && j < hi)
        tmp[k++] = sort_cmp(l->elems[i], l->elems[j], kind) <= 0
                       ? l->elems[i++] : l->elems[j++];
      while (i < mid) tmp[k++] = l->elems[i++];
      while (j < hi) tmp[k++] = l->elems[j++];
    }
    memcpy(l->elems, tmp, (u64)n * 8);
  }
}

// ---------------------------------------------------------------- bit
// Bit operations on int, as functions (bit.and and friends) so the
// logical words and/or/not keep exactly one meaning. Shift counts
// must be 0..63; anything else is a catchable runtime error, never
// a silent mask. shr is arithmetic (sign extends), ushr is logical.

i64 rt_bit_and(i64 a, i64 b) { clear_error(); return a & b; }
i64 rt_bit_or(i64 a, i64 b) { clear_error(); return a | b; }
i64 rt_bit_xor(i64 a, i64 b) { clear_error(); return a ^ b; }
i64 rt_bit_not(i64 a) { clear_error(); return ~a; }
static void check_shift(i64 n) {
  if (n < 0 || n > 63) rt_error("shift count out of range (must be 0 to 63)");
}
i64 rt_bit_shl(i64 a, i64 n) { check_shift(n); clear_error(); return (i64)((u64)a << n); }
i64 rt_bit_shr(i64 a, i64 n) { check_shift(n); clear_error(); return a >> n; }
i64 rt_bit_ushr(i64 a, i64 n) { check_shift(n); clear_error(); return (i64)((u64)a >> n); }

// ---------------------------------------------------------------- str tools 2

i64 rt_str_byte(Str* s, i64 i) {
  if (i < 0 || i >= s->len) rt_error("string index out of bounds");
  clear_error();
  return (u8)s->bytes[i];
}
Str* rt_str_char(i64 code) {
  if (code < 0 || code > 255) rt_error("str.char code out of range (must be 0 to 255)");
  char c = (char)code;
  Str* out = rt_str_new(&c, 1);
  clear_error();
  return out;
}
Str* rt_str_slice(Str* s, i64 start, i64 end) {
  // Clamped to the string: slice never fails on range, which is what
  // lexer-style code wants. start past end gives "".
  if (start < 0) start = 0;
  if (end > s->len) end = s->len;
  if (start > s->len) start = s->len;
  if (end < start) end = start;
  Str* out = rt_str_new(s->bytes + start, end - start);
  clear_error();
  return out;
}
i64 rt_str_index_of(Str* s, Str* sub) {
  clear_error();
  if (sub->len == 0) return 0;
  for (i64 i = 0; i + sub->len <= s->len; i++)
    if (bytes_eq(s->bytes + i, sub->bytes, (u64)sub->len)) return i;
  return -1;
}
Str* rt_str_repeat(Str* s, i64 n) {
  if (n < 0) rt_error("str.repeat count cannot be negative");
  if (s->len > 0 && n > (i64)(1ULL << 40) / s->len) oom_throw();
  Str* out = (Str*)rt_alloc(8 + (u64)(s->len * n) + 1);
  out->len = s->len * n;
  for (i64 i = 0; i < n; i++)
    memcpy(out->bytes + i * s->len, s->bytes, (u64)s->len);
  out->bytes[out->len] = 0;
  clear_error();
  return out;
}

// ---------------------------------------------------------------- fs bytes/paths
// Bytes are list int with values 0..255: the same list a compiler
// builds machine code in, written to disk exactly, NUL bytes and all.

List* rt_fs_read_bytes(Str* path) {
  Str* s = rt_fs_read(path);  // signals failure itself
  List* out = rt_list_new(s->len > 4 ? s->len : 4);
  if (g_last_error) return out;
  for (i64 i = 0; i < s->len; i++) rt_list_push(out, (u8)s->bytes[i]);
  clear_error();
  return out;
}
static Str* bytes_to_str(List* bytes, const char* who) {
  Str* s = (Str*)rt_alloc(8 + (u64)bytes->len + 1);
  s->len = bytes->len;
  for (i64 i = 0; i < bytes->len; i++) {
    i64 v = (i64)bytes->elems[i];
    if (v < 0 || v > 255) {
      signal_error(err_detail_c(who, ": byte value out of range (must be 0 to 255)"));
      return 0;
    }
    s->bytes[i] = (char)v;
  }
  s->bytes[s->len] = 0;
  return s;
}
i64 rt_fs_write_bytes(Str* path, List* bytes) {
  Str* s = bytes_to_str(bytes, "fs.writeBytes");
  if (!s) return 0;
  return rt_fs_write(path, s);
}
i64 rt_fs_append_bytes(Str* path, List* bytes) {
  Str* s = bytes_to_str(bytes, "fs.appendBytes");
  if (!s) return 0;
  return rt_fs_append(path, s);
}
i64 rt_fs_size(Str* path) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.size: invalid path (embedded NUL)"));
    return -1;
  }
#ifdef _WIN32
  HANDLE h = CreateFileA(path->bytes, 0x80000000U, 1, 0, 3, 0x80, 0);
  if (h == (HANDLE)-1) {
    signal_error(err_quoted("fs.size: cannot open '", path));
    return -1;
  }
  i64 size = -1;
  int ok = GetFileSizeEx(h, &size) != 0;
  CloseHandle(h);
  if (!ok) {
    signal_error(err_quoted("fs.size: cannot size '", path));
    return -1;
  }
  clear_error();
  return size;
#else
  // newfstatat(AT_FDCWD, path, &stat, 0); st_size at +48, st_mode at +24.
  char st[144];
  if (sys6(262, -100, (i64)path->bytes, (i64)st, 0, 0, 0) != 0) {
    signal_error(err_quoted("fs.size: cannot open '", path));
    return -1;
  }
  i64 size;
  memcpy(&size, st + 48, 8);
  clear_error();
  return size;
#endif
}
i64 rt_fs_is_dir(Str* path) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.isDir: invalid path (embedded NUL)"));
    return 0;
  }
  clear_error();  // false is an answer, not a failure
#ifdef _WIN32
  DWORD a = GetFileAttributesA(path->bytes);
  return a != 0xFFFFFFFFU && (a & 0x10) != 0;  // FILE_ATTRIBUTE_DIRECTORY
#else
  char st[144];
  if (sys6(262, -100, (i64)path->bytes, (i64)st, 0, 0, 0) != 0) return 0;
  u32 mode;
  memcpy(&mode, st + 24, 4);
  return (mode & 0170000) == 0040000;  // S_IFDIR
#endif
}
i64 rt_fs_mkdir(Str* path) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.mkdir: invalid path (embedded NUL)"));
    return 0;
  }
  if (rt_fs_is_dir(path)) { clear_error(); return 1; }
#ifdef _WIN32
  int ok = CreateDirectoryA(path->bytes, 0) != 0;
#else
  int ok = sys6(83, (i64)path->bytes, 0755, 0, 0, 0, 0) == 0;  // mkdir
#endif
  if (ok) clear_error();
  else signal_error(err_quoted("fs.mkdir: cannot create directory '", path));
  return ok;
}
i64 rt_fs_chmod(Str* path, i64 mode) {
  if (str_has_nul(path)) {
    signal_error(str_from_cstr("fs.chmod: invalid path (embedded NUL)"));
    return 0;
  }
  if (mode < 0 || mode > 4095) {  // 0..0o7777
    signal_error(str_from_cstr(
        "fs.chmod: mode out of range (must be 0 to 4095; 493 is rwxr-xr-x)"));
    return 0;
  }
#ifdef _WIN32
  // Windows has no POSIX permission bits: only the read-only
  // attribute maps, from the owner-write bit (128). Read/execute
  // bits are accepted and ignored; a Windows .exe runs either way.
  DWORD a = GetFileAttributesA(path->bytes);
  if (a == 0xFFFFFFFFU) {
    signal_error(err_quoted("fs.chmod: cannot chmod '", path));
    return 0;
  }
  DWORD want = (mode & 128) ? (a & ~1U) : (a | 1U);  // FILE_ATTRIBUTE_READONLY
  int ok = want == a || SetFileAttributesA(path->bytes, want) != 0;
#else
  int ok = sys6(90, (i64)path->bytes, mode, 0, 0, 0, 0) == 0;  // chmod
#endif
  if (ok) clear_error();
  else signal_error(err_quoted("fs.chmod: cannot chmod '", path));
  return ok;
}
static int is_sep(char c) { return c == '/' || c == '\\'; }
Str* rt_fs_join(Str* a, Str* b) {
  clear_error();
  if (a->len == 0) return rt_str_new(b->bytes, b->len);
  if (b->len == 0) return rt_str_new(a->bytes, a->len);
  int need = !is_sep(a->bytes[a->len - 1]) && !is_sep(b->bytes[0]);
  Str* out = (Str*)rt_alloc(8 + (u64)(a->len + b->len) + 2);
  out->len = a->len + b->len + (need ? 1 : 0);
  memcpy(out->bytes, a->bytes, (u64)a->len);
  if (need) out->bytes[a->len] = '/';
  memcpy(out->bytes + a->len + (need ? 1 : 0), b->bytes, (u64)b->len);
  out->bytes[out->len] = 0;
  return out;
}
Str* rt_fs_dirname(Str* path) {
  clear_error();
  i64 end = path->len;
  while (end > 1 && is_sep(path->bytes[end - 1])) end--;
  i64 i = end - 1;
  while (i >= 0 && !is_sep(path->bytes[i])) i--;
  if (i < 0) return rt_str_new(".", 1);
  if (i == 0) return rt_str_new(path->bytes, 1);
  return rt_str_new(path->bytes, i);
}
Str* rt_fs_basename(Str* path) {
  clear_error();
  i64 end = path->len;
  while (end > 1 && is_sep(path->bytes[end - 1])) end--;
  i64 i = end - 1;
  while (i >= 0 && !is_sep(path->bytes[i])) i--;
  return rt_str_new(path->bytes + i + 1, end - i - 1);
}

// ---------------------------------------------------------------- os

void rt_os_exit(i64 code) { plat_exit((int)code); }
void rt_os_err(Str* s) {
  plat_write(2, s->bytes, (u64)s->len);
  plat_write(2, "\n", 1);
  clear_error();
}
Str* rt_os_name(void) {
  clear_error();
#ifdef _WIN32
  return str_from_cstr("windows");
#else
  return str_from_cstr("linux");
#endif
}
Str* rt_os_cwd(void) {
#ifdef _WIN32
  char* buf = (char*)rt_alloc(4096);
  DWORD n = GetCurrentDirectoryA(4096, buf);
  if (n == 0 || n >= 4096) {
    signal_error(str_from_cstr("os.cwd: cannot read current directory"));
    return rt_str_new("", 0);
  }
  clear_error();
  return rt_str_new(buf, (i64)n);
#else
  char buf[4096];
  i64 r = sys6(79, (i64)buf, sizeof(buf), 0, 0, 0, 0);  // getcwd
  if (r <= 0) {
    signal_error(str_from_cstr("os.cwd: cannot read current directory"));
    return rt_str_new("", 0);
  }
  clear_error();
  return str_from_cstr(buf);
#endif
}

#ifdef _WIN32
// Parse the Windows command line: whitespace separates, double
// quotes group, backslash escapes a quote (simplified MSVC rules).
// The program name (first token) is dropped. Bytes are the ANSI
// code page, as with fs paths.
List* rt_os_args(void) {
  clear_error();
  List* out = rt_list_new(8);
  const char* p = GetCommandLineA();
  int first = 1;
  while (*p) {
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) break;
    char* buf = (char*)rt_alloc(8192);
    i64 n = 0;
    int quoted = 0;
    while (*p && (quoted || (*p != ' ' && *p != '\t'))) {
      if (*p == '\\' && p[1] == '"') { if (n < 8191) buf[n++] = '"'; p += 2; continue; }
      if (*p == '"') { quoted = !quoted; p++; continue; }
      if (n < 8191) buf[n++] = *p;
      p++;
    }
    if (first) first = 0;
    else rt_list_push(out, (u64)rt_str_new(buf, n));
  }
  return out;
}
Str* rt_os_env(Str* name) {
  if (str_has_nul(name)) {
    signal_error(str_from_cstr("os.env: invalid name (embedded NUL)"));
    return rt_str_new("", 0);
  }
  clear_error();  // missing is an answer: ""
  const char* block = GetEnvironmentStringsA();
  if (!block) return rt_str_new("", 0);
  for (const char* e = block; *e; e += cstr_len(e) + 1) {
    // Entries are NAME=value; names compare case-insensitively.
    i64 i = 0;
    while (i < name->len && e[i] && e[i] != '=') {
      char a = e[i], b = name->bytes[i];
      if (a >= 'a' && a <= 'z') a = (char)(a - 32);
      if (b >= 'a' && b <= 'z') b = (char)(b - 32);
      if (a != b) break;
      i++;
    }
    if (i == name->len && e[i] == '=')
      return str_from_cstr(e + i + 1);
  }
  return rt_str_new("", 0);
}
#else
List* rt_os_args(void) {
  clear_error();
  List* out = rt_list_new(8);
  if (!g_initial_stack) return out;
  i64* sp = (i64*)g_initial_stack;
  i64 argc = sp[0];
  for (i64 i = 1; i < argc; i++)
    rt_list_push(out, (u64)str_from_cstr((const char*)sp[1 + i]));
  return out;
}
Str* rt_os_env(Str* name) {
  if (str_has_nul(name)) {
    signal_error(str_from_cstr("os.env: invalid name (embedded NUL)"));
    return rt_str_new("", 0);
  }
  clear_error();
  if (!g_initial_stack) return rt_str_new("", 0);
  i64* sp = (i64*)g_initial_stack;
  i64 argc = sp[0];
  char** envp = (char**)(sp + 1 + argc + 1);
  for (i64 i = 0; envp[i]; i++) {
    const char* e = envp[i];
    i64 j = 0;
    while (j < name->len && e[j] && e[j] == name->bytes[j]) j++;
    if (j == name->len && e[j] == '=')
      return str_from_cstr(e + j + 1);
  }
  return rt_str_new("", 0);
}
#endif

// ---------------------------------------------------------------- json
//
// A small strict JSON reader. json.get searches the top-level object for a
// key and returns its value: unescaped text for strings, the literal token
// for numbers/booleans/null, and the raw slice for objects/arrays.

typedef struct { const char* p; const char* end; } Json;

static void json_ws(Json* j) {
  while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) j->p++;
}
// Parse a JSON string at j->p (must point at '"'). If out != NULL, writes the
// unescaped text (up to cap) and sets *outlen. Returns 1 on success.
static int json_string(Json* j, char* out, u64 cap, u64* outlen) {
  if (j->p >= j->end || *j->p != '"') return 0;
  j->p++;
  u64 n = 0;
  while (j->p < j->end) {
    char c = *j->p++;
    if (c == '"') { if (outlen) *outlen = n; return 1; }
    if ((unsigned char)c < 0x20) return 0;
    char emit[4]; int en = 1; emit[0] = c;
    if (c == '\\') {
      if (j->p >= j->end) return 0;
      char e = *j->p++;
      switch (e) {
        case '"': emit[0] = '"'; break;
        case '\\': emit[0] = '\\'; break;
        case '/': emit[0] = '/'; break;
        case 'b': emit[0] = '\b'; break;
        case 'f': emit[0] = '\f'; break;
        case 'n': emit[0] = '\n'; break;
        case 'r': emit[0] = '\r'; break;
        case 't': emit[0] = '\t'; break;
        case 'u': {
          if (j->end - j->p < 4) return 0;
          unsigned cp = 0;
          for (int i = 0; i < 4; i++) {
            char h = *j->p++; cp <<= 4;
            if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
            else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
            else return 0;
          }
          // Surrogate pair.
          if (cp >= 0xD800 && cp <= 0xDBFF && j->end - j->p >= 6 &&
              j->p[0] == '\\' && j->p[1] == 'u') {
            const char* save = j->p;
            j->p += 2; unsigned lo = 0; int ok = 1;
            for (int i = 0; i < 4; i++) {
              char h = *j->p++; lo <<= 4;
              if (h >= '0' && h <= '9') lo |= (unsigned)(h - '0');
              else if (h >= 'a' && h <= 'f') lo |= (unsigned)(h - 'a' + 10);
              else if (h >= 'A' && h <= 'F') lo |= (unsigned)(h - 'A' + 10);
              else { ok = 0; break; }
            }
            if (ok && lo >= 0xDC00 && lo <= 0xDFFF)
              cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            else j->p = save;
          }
          // A lone surrogate (unpaired high, or any low) has no valid
          // UTF-8 encoding; emit U+FFFD replacement instead.
          if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
          if (cp < 0x80) { emit[0] = (char)cp; en = 1; }
          else if (cp < 0x800) {
            emit[0] = (char)(0xC0 | (cp >> 6)); emit[1] = (char)(0x80 | (cp & 0x3F)); en = 2;
          } else if (cp < 0x10000) {
            emit[0] = (char)(0xE0 | (cp >> 12)); emit[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
            emit[2] = (char)(0x80 | (cp & 0x3F)); en = 3;
          } else {
            emit[0] = (char)(0xF0 | (cp >> 18)); emit[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
            emit[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); emit[3] = (char)(0x80 | (cp & 0x3F)); en = 4;
          }
          break;
        }
        default: return 0;
      }
    }
    for (int i = 0; i < en; i++) {
      if (out && n + 1 < cap) out[n] = emit[i];
      n++;
    }
  }
  return 0;
}
static int json_value(Json* j, int depth);
static int json_number(Json* j) {
  const char* p = j->p;
  if (p < j->end && *p == '-') p++;
  if (p >= j->end) return 0;
  if (*p == '0') p++;
  else if (*p >= '1' && *p <= '9') { while (p < j->end && *p >= '0' && *p <= '9') p++; }
  else return 0;
  if (p < j->end && *p == '.') {
    p++;
    if (p >= j->end || *p < '0' || *p > '9') return 0;
    while (p < j->end && *p >= '0' && *p <= '9') p++;
  }
  if (p < j->end && (*p == 'e' || *p == 'E')) {
    p++;
    if (p < j->end && (*p == '+' || *p == '-')) p++;
    if (p >= j->end || *p < '0' || *p > '9') return 0;
    while (p < j->end && *p >= '0' && *p <= '9') p++;
  }
  j->p = p;
  return 1;
}
static int json_value(Json* j, int depth) {
  // Nesting depth limit: documents nested deeper than 200 levels are
  // invalid (protects the C stack from hostile input).
  if (depth > 200) return 0;
  json_ws(j);
  if (j->p >= j->end) return 0;
  char c = *j->p;
  if (c == '"') return json_string(j, 0, 0, 0);
  if (c == '{') {
    j->p++; json_ws(j);
    if (j->p < j->end && *j->p == '}') { j->p++; return 1; }
    for (;;) {
      json_ws(j);
      if (!json_string(j, 0, 0, 0)) return 0;
      json_ws(j);
      if (j->p >= j->end || *j->p != ':') return 0;
      j->p++;
      if (!json_value(j, depth + 1)) return 0;
      json_ws(j);
      if (j->p < j->end && *j->p == ',') { j->p++; continue; }
      if (j->p < j->end && *j->p == '}') { j->p++; return 1; }
      return 0;
    }
  }
  if (c == '[') {
    j->p++; json_ws(j);
    if (j->p < j->end && *j->p == ']') { j->p++; return 1; }
    for (;;) {
      if (!json_value(j, depth + 1)) return 0;
      json_ws(j);
      if (j->p < j->end && *j->p == ',') { j->p++; continue; }
      if (j->p < j->end && *j->p == ']') { j->p++; return 1; }
      return 0;
    }
  }
  if (c == 't') {
    if (j->end - j->p >= 4 && bytes_eq(j->p, "true", 4)) { j->p += 4; return 1; }
    return 0;
  }
  if (c == 'f') {
    if (j->end - j->p >= 5 && bytes_eq(j->p, "false", 5)) { j->p += 5; return 1; }
    return 0;
  }
  if (c == 'n') {
    if (j->end - j->p >= 4 && bytes_eq(j->p, "null", 4)) { j->p += 4; return 1; }
    return 0;
  }
  return json_number(j);
}

i64 rt_json_valid(Str* text) {
  // false is a successful answer, not a failure: it clears lastError
  // and never raises.
  clear_error();
  Json j = {text->bytes, text->bytes + text->len};
  if (!json_value(&j, 0)) return 0;
  json_ws(&j);
  return j.p == j.end;
}

// Find key in top-level object. On success returns 1 and sets val start/end
// and kind: 's' string (raw, still escaped), 'n' number, 'b' bool, 'o' other.
static int json_find(Str* text, Str* key, const char** vstart, const char** vend, char* kind) {
  // Validate the whole document first, exactly like json.valid:
  // trailing garbage, a trailing comma, or an unterminated object
  // after the wanted key must fail, not return the value anyway.
  {
    Json v = {text->bytes, text->bytes + text->len};
    if (!json_value(&v, 0)) return 0;
    json_ws(&v);
    if (v.p != v.end) return 0;
  }
  Json j = {text->bytes, text->bytes + text->len};
  json_ws(&j);
  if (j.p >= j.end || *j.p != '{') return 0;
  j.p++; json_ws(&j);
  if (j.p < j.end && *j.p == '}') return 0;
  char kbuf[1024];
  for (;;) {
    json_ws(&j);
    const char* kstart = j.p;
    u64 klen = 0;
    if (!json_string(&j, kbuf, sizeof(kbuf), &klen)) return 0;
    json_ws(&j);
    if (j.p >= j.end || *j.p != ':') return 0;
    j.p++; json_ws(&j);
    const char* vs = j.p;
    Json probe = j;
    if (!json_value(&probe, 1)) return 0;
    // kbuf only holds the first 1023 bytes of a longer key; comparing
    // klen bytes from it would read past the buffer. Long keys that
    // could match are re-decoded into an arena buffer instead.
    int key_match = 0;
    if ((i64)klen == key->len) {
      if (klen < sizeof(kbuf)) {
        key_match = bytes_eq(kbuf, key->bytes, klen);
      } else {
        char* big = (char*)rt_alloc(klen + 1);
        Json kj = {kstart, text->bytes + text->len};
        u64 blen = 0;
        if (json_string(&kj, big, klen + 1, &blen) && blen == klen)
          key_match = bytes_eq(big, key->bytes, klen);
      }
    }
    if (key_match) {
      *vstart = vs; *vend = probe.p;
      *kind = *vs == '"' ? 's' : (*vs == 't' || *vs == 'f') ? 'b'
              : (*vs == '{' || *vs == '[' || *vs == 'n') ? 'o' : 'n';
      return 1;
    }
    j = probe;
    json_ws(&j);
    if (j.p < j.end && *j.p == ',') { j.p++; continue; }
    return 0;
  }
}

static void json_signal(Str* key) {
  signal_error(err_quoted("json: key not found or invalid JSON, key '", key));
}
Str* rt_json_get(Str* text, Str* key) {
  const char *vs, *ve; char kind;
  if (!json_find(text, key, &vs, &ve, &kind)) {
    json_signal(key);
    return rt_str_new("", 0);
  }
  clear_error();
  if (kind == 's') {
    Json j = {vs, ve};
    u64 cap = (u64)(ve - vs) + 1;
    char* buf = (char*)rt_alloc(cap);
    u64 n = 0;
    if (!json_string(&j, buf, cap, &n)) return rt_str_new("", 0);
    return rt_str_new(buf, (i64)n);
  }
  return rt_str_new(vs, (i64)(ve - vs));
}
i64 rt_json_get_int(Str* text, Str* key) {
  const char *vs, *ve; char kind;
  if (!json_find(text, key, &vs, &ve, &kind)) { json_signal(key); return 0; }
  clear_error();
  if (kind == 'b') return *vs == 't' ? 1 : 0;
  i64 tlen = ve - vs;
  i64 i = 0; int neg = 0;
  if (i < tlen && vs[i] == '-') { neg = 1; i++; }
  u64 v = 0; // unsigned: wraps modulo 2^64, no signed-overflow UB
  while (i < tlen && vs[i] >= '0' && vs[i] <= '9') { v = v * 10 + (u64)(vs[i] - '0'); i++; }
  return neg ? (i64)(0 - v) : (i64)v;
}
double rt_json_get_float(Str* text, Str* key) {
  const char *vs, *ve; char kind;
  if (!json_find(text, key, &vs, &ve, &kind)) { json_signal(key); return 0.0; }
  clear_error();
  Str* tmp = rt_str_new(vs, (i64)(ve - vs));
  return rt_parse_float(tmp);
}
i64 rt_json_get_bool(Str* text, Str* key) {
  const char *vs, *ve; char kind;
  if (!json_find(text, key, &vs, &ve, &kind)) { json_signal(key); return 0; }
  clear_error();
  if (kind == 'b') return *vs == 't';
  if (kind == 'n') {
    // Keep the historical semantics: true iff the integer part is
    // nonzero (as the old getInt-based implementation behaved).
    for (const char* q = vs; q < ve && *q != '.' && *q != 'e' && *q != 'E'; q++)
      if (*q >= '1' && *q <= '9') return 1;
    return 0;
  }
  return 0;
}
Str* rt_json_escape(Str* s) {
  u64 cap = (u64)s->len * 6 + 1;
  char* buf = (char*)rt_alloc(cap);
  u64 n = 0;
  const char* hex = "0123456789abcdef";
  for (i64 i = 0; i < s->len; i++) {
    unsigned char c = (unsigned char)s->bytes[i];
    switch (c) {
      case '"': buf[n++] = '\\'; buf[n++] = '"'; break;
      case '\\': buf[n++] = '\\'; buf[n++] = '\\'; break;
      case '\n': buf[n++] = '\\'; buf[n++] = 'n'; break;
      case '\r': buf[n++] = '\\'; buf[n++] = 'r'; break;
      case '\t': buf[n++] = '\\'; buf[n++] = 't'; break;
      case '\b': buf[n++] = '\\'; buf[n++] = 'b'; break;
      case '\f': buf[n++] = '\\'; buf[n++] = 'f'; break;
      default:
        if (c < 0x20) {
          buf[n++] = '\\'; buf[n++] = 'u'; buf[n++] = '0'; buf[n++] = '0';
          buf[n++] = hex[c >> 4]; buf[n++] = hex[c & 15];
        } else buf[n++] = (char)c;
    }
  }
  Str* out = rt_str_new(buf, (i64)n);
  clear_error();
  return out;
}
Str* rt_json_quote(Str* s) {
  Str* e = rt_json_escape(s);
  Str* out = (Str*)rt_alloc(8 + (u64)e->len + 3);
  out->len = e->len + 2;
  out->bytes[0] = '"';
  memcpy(out->bytes + 1, e->bytes, (u64)e->len);
  out->bytes[e->len + 1] = '"';
  out->bytes[out->len] = 0;
  clear_error();
  return out;
}

// ---------------------------------------------------------------- net
//
// HTTP and HTTPS client. net.get / net.post return the response body;
// net.getH / net.postH additionally take custom request headers as a
// map str str. net.status() and net.header(name) describe the most
// recent response received. Redirects (301/302/303/307/308 with a
// Location header) are followed, at most 5, on every entry point;
// an https -> http downgrade redirect is refused. On failure these
// signal an error (see the errors section): inside try the else block
// runs with the message; outside try they return "" and lastError()
// holds the message, as in earlier versions. HTTPS uses real TLS
// with certificate verification on every hop: WinHTTP (the Windows
// operating system TLS stack) on Windows, and the system OpenSSL
// (libssl.so.3, dynamically linked) on Linux. Verification is never
// disabled. There is no cookie jar: pass a Cookie header explicitly
// with getH/postH and read Set-Cookie with net.header if needed.

typedef struct {
  char host[256];
  char path[2048];
  int port;
  int tls;
} Url;

// Case-insensitive equality of buf[0..n) with a lowercase literal.
static int ci_eq(const char* buf, u64 n, const char* lit) {
  if (cstr_len(lit) != n) return 0;
  for (u64 i = 0; i < n; i++) {
    char c = buf[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    if (c != lit[i]) return 0;
  }
  return 1;
}
// Case-insensitive prefix test: buf[0..n) starts with lowercase lit.
static int ci_prefix(const char* buf, u64 n, const char* lit) {
  u64 ln = cstr_len(lit);
  if (n < ln) return 0;
  return ci_eq(buf, ln, lit);
}
static int ci_str_eq(Str* a, Str* b) {
  if (a->len != b->len) return 0;
  for (i64 i = 0; i < a->len; i++) {
    char ca = a->bytes[i], cb = b->bytes[i];
    if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
    if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
    if (ca != cb) return 0;
  }
  return 1;
}

static int parse_url(const char* p, i64 len, Url* out) {
  const char* end = p + len;
  // Reject control bytes, DEL, space and NUL anywhere in the URL:
  // they enable CRLF request injection and NUL host truncation.
  for (const char* q = p; q < end; q++) {
    unsigned char c = (unsigned char)*q;
    if (c <= 0x20 || c == 0x7f) return 0;
  }
  out->tls = 0;
  if (ci_prefix(p, (u64)(end - p), "https://")) {
    out->tls = 1;
    p += 8;
  } else if (ci_prefix(p, (u64)(end - p), "http://")) {
    p += 7;
  } else return 0;
  // Host: [A-Za-z0-9.-] only (covers localhost and IPv4 literals).
  // Anything else (@ userinfo, _ , [IPv6], %, ...) is rejected.
  const char* hstart = p;
  while (p < end) {
    char c = *p;
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '.' || c == '-')
      p++;
    else break;
  }
  u64 hlen = (u64)(p - hstart);
  if (hlen == 0 || hlen >= sizeof(out->host)) return 0;
  if (hstart[0] == '.' || hstart[0] == '-') return 0;
  for (u64 i = 1; i < hlen; i++)
    if (hstart[i] == '.' && hstart[i - 1] == '.') return 0; // empty label
  if (p < end && *p != ':' && *p != '/' && *p != '?' && *p != '#') return 0;
  memcpy(out->host, hstart, hlen);
  out->host[hlen] = 0;
  out->port = out->tls ? 443 : 80;
  if (p < end && *p == ':') {
    p++;
    // Overflow-safe port: reject as soon as the value exceeds 65535,
    // so e.g. 4294986187 cannot wrap into a valid port. Digits only,
    // and the next byte must be / ? # or the end of the URL.
    int port = 0; int any = 0;
    while (p < end && *p >= '0' && *p <= '9') {
      port = port * 10 + (*p - '0');
      if (port > 65535) return 0;
      p++; any = 1;
    }
    if (!any || port <= 0) return 0;
    if (p < end && *p != '/' && *p != '?' && *p != '#') return 0;
    out->port = port;
  }
  // Fragment (#...) is stripped: it is never sent to the server.
  const char* frag = p;
  while (frag < end && *frag != '#') frag++;
  end = frag;
  // Request target must start with '/': synthesize it when the URL has
  // no path ("http://host", "http://host?x=1" -> "/?x=1").
  if (p >= end) { out->path[0] = '/'; out->path[1] = 0; }
  else if (*p == '?') {
    u64 plen = (u64)(end - p) + 1;
    if (plen >= sizeof(out->path)) return 0;
    out->path[0] = '/';
    memcpy(out->path + 1, p, (u64)(end - p));
    out->path[plen] = 0;
  } else if (*p == '/') {
    u64 plen = (u64)(end - p);
    if (plen >= sizeof(out->path)) return 0;
    memcpy(out->path, p, plen);
    out->path[plen] = 0;
  } else return 0;
  return 1;
}

static int parse_ipv4(const char* s, u8 ip[4]) {
  int part = 0; int val = 0; int digits = 0;
  for (const char* p = s;; p++) {
    if (*p >= '0' && *p <= '9') { val = val * 10 + (*p - '0'); digits++; if (val > 255) return 0; }
    else if (*p == '.' || *p == 0) {
      if (!digits || part > 3) return 0;
      ip[part++] = (u8)val; val = 0; digits = 0;
      if (*p == 0) break;
    } else return 0;
  }
  return part == 4;
}

// ---- custom request headers (validated before anything is sent) ----

typedef struct { Str* name; Str* value; int alive; } ReqHeader;
typedef struct { ReqHeader* items; i64 count; } ReqHeaders;

static Str* err_quoted_suffix(const char* prefix, Str* detail,
                              const char* suffix) {
  u64 pl = cstr_len(prefix), sl = cstr_len(suffix);
  Str* s = (Str*)rt_alloc(8 + pl + (u64)detail->len + 1 + sl + 1);
  s->len = (i64)(pl + (u64)detail->len + 1 + sl);
  memcpy(s->bytes, prefix, pl);
  memcpy(s->bytes + pl, detail->bytes, (u64)detail->len);
  s->bytes[pl + (u64)detail->len] = '\'';
  memcpy(s->bytes + pl + (u64)detail->len + 1, suffix, sl);
  s->bytes[s->len] = 0;
  return s;
}

// RFC 7230 token characters, the only bytes allowed in a header name.
static int header_name_ok(Str* n) {
  if (n->len < 1 || n->len > 128) return 0;
  for (i64 i = 0; i < n->len; i++) {
    unsigned char c = (unsigned char)n->bytes[i];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9'))
      continue;
    switch (c) {
      case '!': case '#': case '$': case '%': case '&': case '\'':
      case '*': case '+': case '-': case '.': case '^': case '_':
      case '`': case '|': case '~':
        continue;
      default:
        return 0;
    }
  }
  return 1;
}

// Headers Born manages itself; setting them would corrupt the request
// framing or fight the transport, so they are rejected up front.
// Content-Type is deliberately not in this list: overriding it (for
// example to application/json on a POST) is a normal use.
static int header_reserved(Str* n) {
  static const char* names[] = {
      "host", "content-length", "connection", "transfer-encoding",
      "trailer", "upgrade", "expect", "keep-alive", "proxy-connection",
      "te",
  };
  for (u64 i = 0; i < sizeof(names) / sizeof(names[0]); i++)
    if (ci_eq(n->bytes, (u64)n->len, names[i])) return 1;
  return 0;
}

// Validate a user header map into a request header list. Returns 1 on
// success; on failure returns 0 with *err set and nothing sent. CRLF
// or control bytes in a name or value are always rejected, never
// stripped-and-sent, so a header can never inject extra headers or a
// second request.
// The hop/resolve helpers are noinline: a Url is 2.3 KB, and inlining
// them into http_request would push its frame past the Windows
// __chkstk threshold, which the freestanding runtime cannot satisfy.
__attribute__((noinline)) static int validate_headers(Map* m, ReqHeaders* out, Str** err) {
  out->items = 0;
  out->count = 0;
  if (!m) return 1;
  i64 alive = 0;
  for (i64 e = 0; e < m->entry_len; e++)
    if (m->entries[e].alive) alive++;
  if (alive > 64) {
    *err = str_from_cstr("net: too many headers (max 64)");
    return 0;
  }
  ReqHeader* items = (ReqHeader*)rt_alloc(
      (u64)(alive > 0 ? alive : 1) * sizeof(ReqHeader));
  i64 n = 0;
  u64 total = 0;
  for (i64 e = 0; e < m->entry_len; e++) {
    if (!m->entries[e].alive) continue;
    Str* name = m->entries[e].key;
    Str* value = (Str*)m->entries[e].val;
    if (!header_name_ok(name)) {
      // Do not echo the name: it may contain control bytes.
      *err = str_from_cstr("net: invalid header name");
      return 0;
    }
    if (header_reserved(name)) {
      *err = err_quoted_suffix("net: header '", name,
                               " is managed by Born and cannot be set");
      return 0;
    }
    for (i64 i = 0; i < n; i++) {
      if (ci_str_eq(items[i].name, name)) {
        *err = err_quoted("net: duplicate header '", name);
        return 0;
      }
    }
    if (value->len > 8192) {
      *err = err_quoted_suffix("net: header value too large for '", name, "");
      return 0;
    }
    for (i64 i = 0; i < value->len; i++) {
      unsigned char c = (unsigned char)value->bytes[i];
      if (c == 0x7f || (c < 0x20 && c != '\t')) {
        *err = err_quoted_suffix("net: invalid header value for '", name, "");
        return 0;
      }
    }
    // Trim leading/trailing optional whitespace, as HTTP parsers do.
    i64 vs = 0, ve = value->len;
    while (vs < ve && (value->bytes[vs] == ' ' || value->bytes[vs] == '\t')) vs++;
    while (ve > vs && (value->bytes[ve - 1] == ' ' || value->bytes[ve - 1] == '\t')) ve--;
    total += (u64)name->len + (u64)(ve - vs) + 4;
    if (total > 32768) {
      *err = str_from_cstr("net: headers too large (max 32768 bytes)");
      return 0;
    }
    items[n].name = rt_str_new(name->bytes, name->len);
    items[n].value = rt_str_new(value->bytes + vs, ve - vs);
    items[n].alive = 1;
    n++;
  }
  out->items = items;
  out->count = n;
  return 1;
}

static int headers_have(ReqHeaders* h, const char* lit) {
  for (i64 i = 0; i < h->count; i++)
    if (h->items[i].alive &&
        ci_eq(h->items[i].name->bytes, (u64)h->items[i].name->len, lit))
      return 1;
  return 0;
}
// On a cross-origin redirect, credentials must not leak to the new
// origin: drop Authorization and Cookie style headers. Other custom
// headers are kept, as browsers and curl do.
static void headers_strip_sensitive(ReqHeaders* h) {
  for (i64 i = 0; i < h->count; i++) {
    Str* n = h->items[i].name;
    if (ci_eq(n->bytes, (u64)n->len, "authorization") ||
        ci_eq(n->bytes, (u64)n->len, "cookie") ||
        ci_eq(n->bytes, (u64)n->len, "proxy-authorization"))
      h->items[i].alive = 0;
  }
}
// When a redirect turns a POST into a GET the body is dropped, and so
// are the headers describing it.
static void headers_drop_content(ReqHeaders* h) {
  for (i64 i = 0; i < h->count; i++) {
    Str* n = h->items[i].name;
    if (ci_prefix(n->bytes, (u64)n->len, "content-"))
      h->items[i].alive = 0;
  }
}

// ---- most recent response, for net.status() / net.header() ----

static i64 g_resp_status;
static Str** g_resp_names;
static Str** g_resp_values;
static i64 g_resp_count;

typedef struct { Str** names; Str** values; i64 count; } RespHeaders;

// Parse a header block (lines of "Name: value", CRLF or LF endings,
// no status line) into name/value lists. Folded continuation lines
// and lines without a colon are skipped, never unfolded. Returns 0
// only when the block has an unreasonable number of headers.
__attribute__((noinline)) static int parse_resp_headers(const char* buf, u64 len, RespHeaders* out) {
  u64 lines = 1;
  for (u64 i = 0; i < len; i++) if (buf[i] == '\n') lines++;
  if (lines > 512) return 0;
  out->names = (Str**)rt_alloc(lines * sizeof(Str*));
  out->values = (Str**)rt_alloc(lines * sizeof(Str*));
  out->count = 0;
  u64 pos = 0;
  while (pos < len) {
    u64 line_start = pos;
    while (pos < len && buf[pos] != '\n') pos++;
    u64 line_end = pos;
    if (line_end > line_start && buf[line_end - 1] == '\r') line_end--;
    if (pos < len) pos++; // skip the LF
    if (line_end == line_start) continue;
    if (buf[line_start] == ' ' || buf[line_start] == '\t') continue;
    u64 colon = line_start;
    while (colon < line_end && buf[colon] != ':') colon++;
    if (colon >= line_end) continue;
    u64 name_end = colon;
    while (name_end > line_start &&
           (buf[name_end - 1] == ' ' || buf[name_end - 1] == '\t'))
      name_end--;
    if (name_end == line_start) continue;
    u64 vstart = colon + 1;
    while (vstart < line_end && (buf[vstart] == ' ' || buf[vstart] == '\t')) vstart++;
    u64 vend = line_end;
    while (vend > vstart && (buf[vend - 1] == ' ' || buf[vend - 1] == '\t')) vend--;
    out->names[out->count] =
        rt_str_new(buf + line_start, (i64)(name_end - line_start));
    out->values[out->count] = rt_str_new(buf + vstart, (i64)(vend - vstart));
    out->count++;
  }
  return 1;
}

static Str* resp_header_first(RespHeaders* h, const char* lit) {
  for (i64 i = 0; i < h->count; i++)
    if (ci_eq(h->names[i]->bytes, (u64)h->names[i]->len, lit))
      return h->values[i];
  return 0;
}

#ifdef _WIN32
typedef u64 SOCKET;
__declspec(dllimport) int WINAPI WSAStartup(u16, void*);
__declspec(dllimport) SOCKET WINAPI socket(int, int, int);
__declspec(dllimport) int WINAPI connect(SOCKET, const void*, int);
__declspec(dllimport) int WINAPI send(SOCKET, const char*, int, int);
__declspec(dllimport) int WINAPI recv(SOCKET, char*, int, int);
__declspec(dllimport) int WINAPI closesocket(SOCKET);
__declspec(dllimport) int WINAPI getaddrinfo(const char*, const char*, const void*, void**);
__declspec(dllimport) void WINAPI freeaddrinfo(void*);
__declspec(dllimport) int WINAPI setsockopt(SOCKET, int, int, const char*, int);

int _fltused = 0;
typedef struct AddrInfo {
  int flags; int family; int socktype; int protocol;
  u64 addrlen; char* canonname; void* addr; struct AddrInfo* next;
} AddrInfo;

static int g_wsa_started;
static SOCKET net_connect(const Url* u) {
  if (!g_wsa_started) {
    static char wsadata[512];
    if (WSAStartup(0x0202, wsadata) != 0) return (SOCKET)-1;
    g_wsa_started = 1;
  }
  char portbuf[16]; fmt_int(portbuf, u->port);
  AddrInfo hints; memset(&hints, 0, sizeof(hints));
  hints.family = 2;      // AF_INET
  hints.socktype = 1;    // SOCK_STREAM
  AddrInfo* res = 0;
  if (getaddrinfo(u->host, portbuf, &hints, (void**)&res) != 0 || !res) return (SOCKET)-1;
  SOCKET s = socket(2, 1, 6);
  if (s == (SOCKET)-1) { freeaddrinfo(res); return s; }
  // Per-operation timeouts so a stalled peer cannot hang forever;
  // the overall response deadline is enforced by the caller.
  DWORD tmo = 15000;
  setsockopt(s, 0xFFFF, 0x1006, (const char*)&tmo, 4); // SOL_SOCKET SO_RCVTIMEO
  setsockopt(s, 0xFFFF, 0x1005, (const char*)&tmo, 4); // SO_SNDTIMEO
  int rc = connect(s, res->addr, (int)res->addrlen);
  freeaddrinfo(res);
  if (rc != 0) { closesocket(s); return (SOCKET)-1; }
  return s;
}
static int net_send_all(SOCKET s, const char* buf, u64 len) {
  while (len > 0) {
    int chunk = len > 0x100000 ? 0x100000 : (int)len;
    int w = send(s, buf, chunk, 0);
    if (w <= 0) return 0;
    buf += w; len -= (u64)w;
  }
  return 1;
}
static i64 net_recv(SOCKET s, char* buf, u64 cap) {
  int r = recv(s, buf, (int)cap, 0);
  return r < 0 ? -1 : r;
}
static void net_close(SOCKET s) { closesocket(s); }
static void net_set_recv_timeout(SOCKET s, i64 ms) {
  if (ms < 1) ms = 1;
  DWORD tmo = (DWORD)ms;
  setsockopt(s, 0xFFFF, 0x1006, (const char*)&tmo, 4);
}
#else
typedef i64 SOCKET;
static int dns_resolve(const char* host, u8 ip[4]) {
  if (parse_ipv4(host, ip)) return 1;
  u64 hlen = cstr_len(host);
  if (ci_eq(host, hlen, "localhost") || ci_eq(host, hlen, "localhost.")) {
    ip[0] = 127; ip[1] = 0; ip[2] = 0; ip[3] = 1; return 1;
  }
  // Find a nameserver in /etc/resolv.conf.
  u8 ns[4] = {8, 8, 8, 8};
  {
    Str* path = str_from_cstr("/etc/resolv.conf");
    g_suppress_error++;
    Str* conf = rt_fs_read(path);
    g_suppress_error--;
    const char* p = conf->bytes;
    const char* end = p + conf->len;
    while (p < end) {
      if (end - p >= 10 && bytes_eq(p, "nameserver", 10)) {
        p += 10;
        while (p < end && (*p == ' ' || *p == '\t')) p++;
        char buf[64]; int n = 0;
        while (p < end && *p != '\n' && *p != ' ' && *p != '\t' && n < 63) buf[n++] = *p++;
        buf[n] = 0;
        u8 parsed[4];
        if (parse_ipv4(buf, parsed)) { memcpy(ns, parsed, 4); break; }
      }
      while (p < end && *p != '\n') p++;
      if (p < end) p++;
    }
  }
  // Build a DNS A query with an unpredictable transaction ID
  // (time + pid + counter) so off-path spoofed replies are rejected
  // by the ID/source checks below.
  static u64 dns_counter;
  u64 mix = (u64)rt_time_millis() * 2654435761ULL ^
            (u64)sys6(39, 0, 0, 0, 0, 0, 0) * 40503ULL ^ // getpid
            (++dns_counter) * 0x9E3779B97F4A7C15ULL;
  mix ^= mix >> 29;
  u16 dns_id = (u16)mix;
  u8 query[512]; int qn = 0;
  query[qn++] = (u8)(dns_id >> 8); query[qn++] = (u8)dns_id; // id
  query[qn++] = 0x01; query[qn++] = 0x00; // rd
  query[qn++] = 0; query[qn++] = 1;       // qdcount
  query[qn++] = 0; query[qn++] = 0;
  query[qn++] = 0; query[qn++] = 0;
  query[qn++] = 0; query[qn++] = 0;
  const char* p = host;
  while (*p) {
    if (p[0] == '.' && p[1] == 0) break; // trailing FQDN dot
    const char* dot = p;
    while (*dot && *dot != '.') dot++;
    int lab = (int)(dot - p);
    if (lab == 0 || lab > 63 || qn + lab + 6 > 512) return 0;
    query[qn++] = (u8)lab;
    memcpy(query + qn, p, (u64)lab); qn += lab;
    p = *dot ? dot + 1 : dot;
  }
  query[qn++] = 0;
  query[qn++] = 0; query[qn++] = 1; // A
  query[qn++] = 0; query[qn++] = 1; // IN
  i64 s = sys6(41, 2, 2, 17, 0, 0, 0); // socket AF_INET SOCK_DGRAM UDP
  if (s < 0) return 0;
  // Receive timeout 5s: setsockopt SO_RCVTIMEO (20) level SOL_SOCKET (1).
  i64 tv[2] = {5, 0};
  sys6(54, s, 1, 20, (i64)tv, 16, 0);
  u8 addr[16]; memset(addr, 0, 16);
  addr[0] = 2; addr[1] = 0;               // AF_INET
  addr[2] = 0; addr[3] = 53;              // port 53
  memcpy(addr + 4, ns, 4);
  if (sys6(44, s, (i64)query, qn, 0, (i64)addr, 16) < 0) { sys6(3, s, 0, 0, 0, 0, 0); return 0; }
  static u8 resp[2048];
  i64 rn = -1;
  // Accept only a response from the queried server, with our ID and
  // the QR (response) bit set. Keep waiting (bounded by an overall
  // 5s deadline) past packets that fail validation.
  i64 dns_deadline = rt_time_millis() + 5000;
  for (;;) {
    i64 remain = dns_deadline - rt_time_millis();
    if (remain <= 0) break;
    i64 tv2[2] = {remain / 1000, (remain % 1000) * 1000};
    sys6(54, s, 1, 20, (i64)tv2, 16, 0);
    u8 src[16]; memset(src, 0, 16);
    int src_len = 16;
    rn = sys6(45, s, (i64)resp, sizeof(resp), 0, (i64)src, (i64)&src_len);
    if (rn < 0) { rn = -1; break; }
    if (rn < 12) continue;
    if (src[0] != 2 || src[2] != 0 || src[3] != 53) continue;
    if (!bytes_eq((const char*)src + 4, (const char*)ns, 4)) continue;
    if (resp[0] != (u8)(dns_id >> 8) || resp[1] != (u8)dns_id) continue;
    if (!(resp[2] & 0x80)) continue; // QR bit: must be a response
    if ((resp[3] & 0x0F) != 0) { rn = -1; break; } // rcode error
    break;
  }
  sys6(3, s, 0, 0, 0, 0, 0);
  if (rn < 12) return 0;
  int qd = (resp[4] << 8) | resp[5];
  int an = (resp[6] << 8) | resp[7];
  int off = 12;
  for (int i = 0; i < qd; i++) {
    while (off < rn && resp[off] != 0) {
      if ((resp[off] & 0xC0) == 0xC0) { off += 2; goto qdone; }
      off += resp[off] + 1;
    }
    off++;
  qdone:
    off += 4;
    if (off > rn) return 0;
  }
  for (int i = 0; i < an; i++) {
    if (off + 12 > rn) return 0;
    if ((resp[off] & 0xC0) == 0xC0) off += 2;
    else { while (off < rn && resp[off] != 0) off += resp[off] + 1; off++; }
    if (off + 10 > rn) return 0;
    int type = (resp[off] << 8) | resp[off + 1];
    int rdlen = (resp[off + 8] << 8) | resp[off + 9];
    off += 10;
    if (off + rdlen > rn) return 0;
    if (type == 1 && rdlen == 4) { memcpy(ip, resp + off, 4); return 1; }
    off += rdlen;
  }
  return 0;
}
static SOCKET net_connect(const Url* u) {
  u8 ip[4];
  if (!dns_resolve(u->host, ip)) return -1;
  i64 s = sys6(41, 2, 1, 6, 0, 0, 0); // AF_INET SOCK_STREAM TCP
  if (s < 0) return -1;
  i64 tv[2] = {15, 0};
  sys6(54, s, 1, 20, (i64)tv, 16, 0); // SO_RCVTIMEO
  sys6(54, s, 1, 21, (i64)tv, 16, 0); // SO_SNDTIMEO
  u8 addr[16]; memset(addr, 0, 16);
  addr[0] = 2; addr[1] = 0;
  addr[2] = (u8)(u->port >> 8); addr[3] = (u8)u->port;
  memcpy(addr + 4, ip, 4);
  if (sys6(42, s, (i64)addr, 16, 0, 0, 0) < 0) { sys6(3, s, 0, 0, 0, 0, 0); return -1; }
  return s;
}
static int net_send_all(SOCKET s, const char* buf, u64 len) {
  while (len > 0) {
    i64 w = sys6(44, s, (i64)buf, (i64)len, 0x4000, 0, 0); // sendto MSG_NOSIGNAL
    if (w <= 0) return 0;
    buf += w; len -= (u64)w;
  }
  return 1;
}
static i64 net_recv(SOCKET s, char* buf, u64 cap) {
  return sys6(45, s, (i64)buf, (i64)cap, 0, 0, 0);
}
static void net_close(SOCKET s) { sys6(3, s, 0, 0, 0, 0, 0); }
static void net_set_recv_timeout(SOCKET s, i64 ms) {
  if (ms < 1) ms = 1;
  i64 tv[2] = {ms / 1000, (ms % 1000) * 1000};
  sys6(54, s, 1, 20, (i64)tv, 16, 0); // setsockopt SO_RCVTIMEO
}
#endif

// One completed request/response exchange (one redirect hop).
typedef struct { int status; RespHeaders headers; Str* body; } Hop;

#ifdef _WIN32
// ---- HTTPS on Windows: WinHTTP, the OS TLS stack. Certificate
// verification is WinHTTP's default and stays on. WinHTTP's own
// redirect, cookie and authentication handling is disabled so the
// shared redirect logic above the transport decides everything,
// exactly as on Linux.
typedef unsigned short u16w;
__declspec(dllimport) void* WINAPI WinHttpOpen(const u16w*, DWORD, const u16w*, const u16w*, DWORD);
__declspec(dllimport) void* WINAPI WinHttpConnect(void*, const u16w*, u16w, DWORD);
__declspec(dllimport) void* WINAPI WinHttpOpenRequest(void*, const u16w*, const u16w*, const u16w*, const u16w*, const u16w**, DWORD);
__declspec(dllimport) BOOL WINAPI WinHttpSendRequest(void*, const u16w*, DWORD, void*, DWORD, DWORD, u64);
__declspec(dllimport) BOOL WINAPI WinHttpReceiveResponse(void*, void*);
__declspec(dllimport) BOOL WINAPI WinHttpQueryDataAvailable(void*, DWORD*);
__declspec(dllimport) BOOL WINAPI WinHttpReadData(void*, void*, DWORD, DWORD*);
__declspec(dllimport) BOOL WINAPI WinHttpCloseHandle(void*);
__declspec(dllimport) BOOL WINAPI WinHttpSetTimeouts(void*, int, int, int, int);
__declspec(dllimport) BOOL WINAPI WinHttpSetOption(void*, DWORD, void*, DWORD);
__declspec(dllimport) BOOL WINAPI WinHttpQueryHeaders(void*, DWORD, const u16w*, void*, DWORD*, DWORD*);
__declspec(dllimport) int WINAPI MultiByteToWideChar(unsigned int, DWORD, const char*, int, u16w*, int);
__declspec(dllimport) int WINAPI WideCharToMultiByte(unsigned int, DWORD, const u16w*, int, char*, int, const char*, BOOL*);

static u16w* to_wide(const char* s) {
  u64 n = cstr_len(s);
  u16w* buf = (u16w*)rt_alloc((n + 1) * 2 + 2);
  // CP_UTF8 = 65001. Host/path text is UTF-8 bytes in Born strings.
  if (MultiByteToWideChar(65001, 0, s, -1, buf, (int)(n + 1)) == 0) {
    for (u64 i = 0; i < n; i++) buf[i] = (u8)s[i];
    buf[n] = 0;
  }
  return buf;
}

// Returns 1 and fills *out on success, 0 on failure.
__attribute__((noinline)) static int winhttp_hop(const Url* u, Str* body, int is_post,
                       ReqHeaders* hdrs, i64 deadline, Hop* out) {
  static const u16w agent[] = {'B', 'o', 'r', 'n', 0};
  static const u16w get_m[] = {'G', 'E', 'T', 0};
  static const u16w post_m[] = {'P', 'O', 'S', 'T', 0};
  i64 remain = deadline - rt_time_millis();
  if (remain <= 0) return 0;
  // WINHTTP_ACCESS_TYPE_NO_PROXY = 1: direct connection, same as the
  // Linux path (no proxy configuration is read).
  void* session = WinHttpOpen(agent, 1, 0, 0, 0);
  if (!session) return 0;
  // resolve/connect/send/receive timeouts (ms), each capped by the
  // time left in the overall deadline: a stalled peer cannot hold
  // the request (or a redirect chain) forever.
  int cap = remain > 30000 ? 30000 : (int)remain;
  WinHttpSetTimeouts(session, cap < 10000 ? cap : 10000,
                     cap < 15000 ? cap : 15000, cap < 15000 ? cap : 15000, cap);
  void* conn = WinHttpConnect(session, to_wide(u->host), (u16w)u->port, 0);
  if (!conn) { WinHttpCloseHandle(session); return 0; }
  // WINHTTP_FLAG_SECURE = 0x00800000: TLS with certificate verification.
  void* req = WinHttpOpenRequest(conn, is_post ? post_m : get_m,
                                 to_wide(u->path), 0, 0, 0, 0x00800000U);
  if (!req) { WinHttpCloseHandle(conn); WinHttpCloseHandle(session); return 0; }
  // WINHTTP_OPTION_DISABLE_FEATURE = 63 with WINHTTP_DISABLE_COOKIES
  // (1) | WINHTTP_DISABLE_REDIRECTS (2) | WINHTTP_DISABLE_AUTHENTICATION
  // (4): redirects are followed by Born's shared logic (with its
  // downgrade refusal and credential stripping), no cookie jar is
  // kept, and no credentials are answered automatically. If this
  // cannot be set, fail rather than silently change semantics.
  DWORD disable = 1 | 2 | 4;
  if (!WinHttpSetOption(req, 63, &disable, 4)) {
    WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session); return 0;
  }
  // WINHTTP_OPTION_REDIRECT_POLICY = 88, NEVER = 0 (best effort; the
  // disable above already covers it where supported).
  DWORD never = 0;
  WinHttpSetOption(req, 88, &never, 4);
  // Build the custom header block ("Name: value\r\n" lines). A POST
  // without a custom Content-Type gets the historical default.
  u64 hcap = 64;
  for (i64 i = 0; i < hdrs->count; i++)
    if (hdrs->items[i].alive)
      hcap += (u64)hdrs->items[i].name->len +
              (u64)hdrs->items[i].value->len + 4;
  char* hbuf = (char*)rt_alloc(hcap);
  u64 hn = 0;
  for (i64 i = 0; i < hdrs->count; i++) {
    if (!hdrs->items[i].alive) continue;
    Str* name = hdrs->items[i].name;
    Str* value = hdrs->items[i].value;
    memcpy(hbuf + hn, name->bytes, (u64)name->len); hn += (u64)name->len;
    hbuf[hn++] = ':';
    if (value->len > 0) {
      hbuf[hn++] = ' ';
      memcpy(hbuf + hn, value->bytes, (u64)value->len); hn += (u64)value->len;
    }
    hbuf[hn++] = '\r'; hbuf[hn++] = '\n';
  }
  if (is_post && !headers_have(hdrs, "content-type")) {
    const char* ct = "Content-Type: text/plain\r\n";
    u64 ctl = cstr_len(ct);
    memcpy(hbuf + hn, ct, ctl); hn += ctl;
  }
  hbuf[hn] = 0;
  DWORD body_len = is_post && body ? (DWORD)body->len : 0;
  int ok = WinHttpSendRequest(req, hn > 0 ? to_wide(hbuf) : 0,
                              hn > 0 ? (DWORD)-1 : 0,
                              body_len ? (void*)body->bytes : 0,
                              body_len, body_len, 0) &&
           WinHttpReceiveResponse(req, 0);
  if (!ok) {
    WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session); return 0;
  }
  // Status code: WINHTTP_QUERY_STATUS_CODE (19) as a number
  // (WINHTTP_QUERY_FLAG_NUMBER = 0x20000000).
  DWORD status = 0, slen = 4;
  if (!WinHttpQueryHeaders(req, 19 | 0x20000000U, 0, &status, &slen, 0) ||
      status < 100 || status > 599) {
    WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session); return 0;
  }
  // Raw header block: WINHTTP_QUERY_RAW_HEADERS_CRLF = 22. Query the
  // size first (buffer NULL), then read it.
  DWORD hlen = 0;
  WinHttpQueryHeaders(req, 22, 0, 0, &hlen, 0);
  if (hlen == 0 || alloc_would_oom(hlen + 2)) {
    WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    if (hlen != 0) oom_throw();
    return 0;
  }
  u16w* wbuf = (u16w*)rt_alloc(hlen + 2);
  if (!WinHttpQueryHeaders(req, 22, 0, wbuf, &hlen, 0)) {
    WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session); return 0;
  }
  int need = WideCharToMultiByte(65001, 0, wbuf, -1, 0, 0, 0, 0);
  if (need <= 0 || alloc_would_oom((u64)need)) {
    WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    if (need > 0) oom_throw();
    return 0;
  }
  char* raw = (char*)rt_alloc((u64)need);
  if (WideCharToMultiByte(65001, 0, wbuf, -1, raw, need, 0, 0) <= 0) {
    WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session); return 0;
  }
  u64 raw_len = (u64)need - 1;
  // The raw block starts with the status line; skip it.
  u64 hstart = 0;
  if (raw_len >= 5 && bytes_eq(raw, "HTTP/", 5)) {
    while (hstart < raw_len && raw[hstart] != '\n') hstart++;
    if (hstart < raw_len) hstart++;
  }
  RespHeaders resp;
  if (!parse_resp_headers(raw + hstart, raw_len - hstart, &resp)) {
    WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session); return 0;
  }
  u64 capb = 65536, len = 0;
  if (alloc_would_oom(capb)) {
    WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session); oom_throw();
  }
  char* buf = (char*)rt_alloc(capb);
  while (ok) {
    if (rt_time_millis() > deadline) { ok = 0; break; }
    DWORD avail = 0;
    if (!WinHttpQueryDataAvailable(req, &avail)) { ok = 0; break; }
    if (avail == 0) break;
    if (len + avail + 1 > capb) {
      if (alloc_would_oom(capb * 2 + avail)) {
        WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
        WinHttpCloseHandle(session); oom_throw();
      }
      char* nb = (char*)rt_alloc(capb * 2 + avail);
      memcpy(nb, buf, len); buf = nb; capb = capb * 2 + avail;
    }
    DWORD got = 0;
    if (!WinHttpReadData(req, buf + len, avail, &got)) { ok = 0; break; }
    if (got == 0) break;
    len += got;
  }
  WinHttpCloseHandle(req);
  WinHttpCloseHandle(conn);
  WinHttpCloseHandle(session);
  if (!ok) return 0;
  // WinHTTP already decoded chunked bodies and honored
  // Content-Length; a 204/304 response has no body by definition.
  if (status == 204 || status == 304) len = 0;
  out->status = (int)status;
  out->headers = resp;
  out->body = rt_str_new(buf, (i64)len);
  return 1;
}
#else
// ---- HTTPS on Linux: system OpenSSL, dynamically linked by the
// compiler when a program uses net (DT_NEEDED libssl.so.3). These are
// the real OpenSSL entry points; certificate chain and hostname
// verification are switched on below and never disabled.
void* TLS_client_method(void);
void* SSL_CTX_new(const void* method);
int SSL_CTX_set_default_verify_paths(void* ctx);
void SSL_CTX_set_verify(void* ctx, int mode, void* callback);
void* SSL_new(void* ctx);
int SSL_set_fd(void* ssl, int fd);
int SSL_set1_host(void* ssl, const char* name);
long SSL_ctrl(void* ssl, int cmd, long larg, void* parg);
int SSL_connect(void* ssl);
int SSL_write(void* ssl, const void* buf, int num);
int SSL_read(void* ssl, void* buf, int num);
int SSL_shutdown(void* ssl);
void SSL_free(void* ssl);
void SSL_CTX_free(void* ctx);
long SSL_get_verify_result(const void* ssl);
int SSL_get_error(const void* ssl, int ret);

// Wrap a connected socket in TLS. Returns the SSL object or NULL.
static void* tls_wrap(SOCKET s, const char* host, void** ctx_out) {
  *ctx_out = 0;
  void* ctx = SSL_CTX_new(TLS_client_method());
  if (!ctx) return 0;
  SSL_CTX_set_verify(ctx, 1, 0);  // SSL_VERIFY_PEER
  if (!SSL_CTX_set_default_verify_paths(ctx)) {
    SSL_CTX_free(ctx);
    return 0;
  }
  void* ssl = SSL_new(ctx);
  if (!ssl) { SSL_CTX_free(ctx); return 0; }
  SSL_set_fd(ssl, (int)s);
  SSL_ctrl(ssl, 55, 0, (void*)host);  // SNI: SSL_CTRL_SET_TLSEXT_HOSTNAME
  SSL_set1_host(ssl, host);           // hostname verification
  if (SSL_connect(ssl) != 1 || SSL_get_verify_result(ssl) != 0) {
    SSL_free(ssl);
    SSL_CTX_free(ctx);
    return 0;
  }
  *ctx_out = ctx;
  return ssl;
}

// SSL_write may write only part of the buffer; loop until done.
static int ssl_write_all(void* ssl, const char* buf, u64 len) {
  while (len > 0) {
    int chunk = len > 0x100000 ? 0x100000 : (int)len;
    int w = SSL_write(ssl, buf, chunk);
    if (w <= 0) return 0;
    buf += w; len -= (u64)w;
  }
  return 1;
}
#endif

static u64 append_bytes(char* dst, u64 n, const char* s, u64 len) {
  memcpy(dst + n, s, len);
  return n + len;
}
static u64 append_cstr(char* dst, u64 n, const char* s) {
  return append_bytes(dst, n, s, cstr_len(s));
}

// Raw-socket hop: HTTP on both systems, HTTPS via OpenSSL on Linux.
// (Windows HTTPS goes through WinHTTP above.) Returns 1 and fills
// *out, or 0 with *err set. The socket is always closed before an
// error is reported or an OOM unwinds.
__attribute__((noinline)) static int raw_hop(const Url* u, Str* body, int is_post,
                   ReqHeaders* hdrs, i64 deadline, Hop* out, Str** err) {
  SOCKET s = net_connect(u);
  if ((i64)s < 0) {
    *err = err_quoted("net: cannot connect to '", str_from_cstr(u->host));
    return 0;
  }
  void* ssl = 0;
  void* ssl_ctx = 0;
  (void)ssl_ctx; // used by the Linux TLS path below
#ifndef _WIN32
  if (u->tls) {
    ssl = tls_wrap(s, u->host, &ssl_ctx);
    if (!ssl) {
      net_close(s);
      *err = err_quoted(
          "net: TLS handshake or certificate verification failed for '",
          str_from_cstr(u->host));
      return 0;
    }
  }
#endif
  // Build request head, sized for the path, host and custom headers.
  u64 hcap = 512 + cstr_len(u->path) + cstr_len(u->host);
  for (i64 i = 0; i < hdrs->count; i++)
    if (hdrs->items[i].alive)
      hcap += (u64)hdrs->items[i].name->len +
              (u64)hdrs->items[i].value->len + 4;
  if (alloc_would_oom(hcap)) {
#ifndef _WIN32
    if (ssl) { SSL_free(ssl); SSL_CTX_free(ssl_ctx); }
#endif
    net_close(s);
    oom_throw();
  }
  char* head = (char*)rt_alloc(hcap);
  u64 hn = 0;
  hn = append_cstr(head, hn, is_post ? "POST " : "GET ");
  hn = append_cstr(head, hn, u->path);
  hn = append_cstr(head, hn, " HTTP/1.0\r\nHost: ");
  hn = append_cstr(head, hn, u->host);
  if (u->port != (u->tls ? 443 : 80)) {
    head[hn++] = ':';
    hn += (u64)fmt_int(head + hn, u->port);
  }
  hn = append_cstr(head, hn, "\r\nUser-Agent: Born\r\nConnection: close\r\n");
  for (i64 i = 0; i < hdrs->count; i++) {
    if (!hdrs->items[i].alive) continue;
    Str* name = hdrs->items[i].name;
    Str* value = hdrs->items[i].value;
    hn = append_bytes(head, hn, name->bytes, (u64)name->len);
    head[hn++] = ':';
    if (value->len > 0) {
      head[hn++] = ' ';
      hn = append_bytes(head, hn, value->bytes, (u64)value->len);
    }
    head[hn++] = '\r'; head[hn++] = '\n';
  }
  if (is_post) {
    if (!headers_have(hdrs, "content-type"))
      hn = append_cstr(head, hn, "Content-Type: text/plain\r\n");
    hn = append_cstr(head, hn, "Content-Length: ");
    hn += (u64)fmt_int(head + hn, body ? body->len : 0);
    head[hn++] = '\r'; head[hn++] = '\n';
  }
  head[hn++] = '\r'; head[hn++] = '\n';

  int send_ok;
  if (ssl) {
#ifndef _WIN32
    send_ok = ssl_write_all(ssl, head, hn);
    if (send_ok && is_post && body && body->len > 0)
      send_ok = ssl_write_all(ssl, body->bytes, (u64)body->len);
#else
    send_ok = 0;
#endif
  } else {
    send_ok = net_send_all(s, head, hn);
    if (send_ok && is_post && body && body->len > 0)
      send_ok = net_send_all(s, body->bytes, (u64)body->len);
  }
  if (!send_ok) {
#ifndef _WIN32
    if (ssl) { SSL_free(ssl); SSL_CTX_free(ssl_ctx); }
#endif
    net_close(s);
    *err = err_quoted("net: request failed for '", str_from_cstr(u->host));
    return 0;
  }
  u64 cap = 65536, len = 0;
  if (alloc_would_oom(cap)) {
#ifndef _WIN32
    if (ssl) { SSL_free(ssl); SSL_CTX_free(ssl_ctx); }
#endif
    net_close(s);
    oom_throw();
  }
  char* buf = (char*)rt_alloc(cap);
  int recv_failed = 0;
  for (;;) {
    i64 remain = deadline - rt_time_millis();
    if (remain <= 0) { recv_failed = 1; break; }
    // Bound this recv by the time left, not a fresh per-recv window.
    net_set_recv_timeout(s, remain < 15000 ? remain : 15000);
    if (len + 32768 > cap) {
      if (alloc_would_oom(cap * 2)) {
#ifndef _WIN32
        if (ssl) { SSL_free(ssl); SSL_CTX_free(ssl_ctx); }
#endif
        net_close(s);
        oom_throw();
      }
      char* nb = (char*)rt_alloc(cap * 2);
      memcpy(nb, buf, len); buf = nb; cap *= 2;
    }
    i64 got;
    if (ssl) {
#ifndef _WIN32
      got = SSL_read(ssl, buf + len, 32768);
      if (got <= 0) {
        // Connection close ends the body (many servers close
        // without close_notify, which OpenSSL reports as a generic
        // SSL error); Content-Length / chunked validation below
        // catches a truncated body. A receive timeout surfaces as
        // WANT_READ=2 / WANT_WRITE=3 and is a failure.
        int e = SSL_get_error(ssl, (int)got);
        if (e == 2 || e == 3) recv_failed = 1;
        if (rt_time_millis() >= deadline) recv_failed = 1;
        break;
      }
#else
      got = 0;
#endif
    } else {
      got = net_recv(s, buf + len, 32768);
      if (got < 0) { recv_failed = 1; break; }
      if (got == 0) break;
    }
    len += (u64)got;
  }
#ifndef _WIN32
  if (ssl) { SSL_shutdown(ssl); SSL_free(ssl); SSL_CTX_free(ssl_ctx); }
#endif
  net_close(s);
  if (recv_failed) {
    *err = err_quoted("net: request failed for '", str_from_cstr(u->host));
    return 0;
  }
  // Parse the response. Interim 1xx responses (100 Continue, 103
  // Early Hints, ...) carry headers only; skip them and parse the
  // final response that follows in the same stream. 101 Switching
  // Protocols is final (and unsupported beyond returning its body).
  u64 offset = 0;
  int status = 0;
  u64 split = 0;      // start of the final response body
  u64 lines_start = 0; // start of the final header lines
  for (;;) {
    u64 found = 0;
    for (u64 i = offset; i + 3 < len; i++) {
      if (buf[i] == '\r' && buf[i + 1] == '\n' &&
          buf[i + 2] == '\r' && buf[i + 3] == '\n') {
        split = i + 4; found = 1; break;
      }
    }
    if (!found) goto bad_response;
    // Status line must look like "HTTP/<digit>.<digit> <NNN>...".
    if (len - offset < 12 || !bytes_eq(buf + offset, "HTTP/", 5) ||
        buf[offset + 5] < '0' || buf[offset + 5] > '9' ||
        buf[offset + 6] != '.' ||
        buf[offset + 7] < '0' || buf[offset + 7] > '9' ||
        buf[offset + 8] != ' ' ||
        buf[offset + 9] < '0' || buf[offset + 9] > '9' ||
        buf[offset + 10] < '0' || buf[offset + 10] > '9' ||
        buf[offset + 11] < '0' || buf[offset + 11] > '9' ||
        (buf[offset + 12] != ' ' && buf[offset + 12] != '\r'))
      goto bad_response;
    status = (buf[offset + 9] - '0') * 100 +
             (buf[offset + 10] - '0') * 10 + (buf[offset + 11] - '0');
    if (status < 100 || status > 599) goto bad_response;
    if (status >= 100 && status < 200 && status != 101) {
      offset = split;
      continue;
    }
    // Header lines start after the status line.
    lines_start = offset;
    while (lines_start + 1 < split &&
           !(buf[lines_start] == '\r' && buf[lines_start + 1] == '\n'))
      lines_start++;
    lines_start += 2;
    break;
  }
  {
    RespHeaders resp;
    u64 head_end = split - 4; // index of the CRLFCRLF
    if (lines_start > head_end ||
        !parse_resp_headers(buf + lines_start, head_end - lines_start, &resp))
      goto bad_response;
    out->status = status;
    out->headers = resp;
  }
  {
    const char* body_p = buf + split;
    u64 body_len = len - split;
    // 204 No Content and 304 Not Modified have no body, whatever a
    // stray Content-Length or Transfer-Encoding claims.
    if (status == 204 || status == 304) {
      out->body = rt_str_new("", 0);
      return 1;
    }
    // Chunked decoding applies only when a Transfer-Encoding header
    // actually says so. Content-Length is honored otherwise.
    int chunked = 0;
    for (i64 hi = 0; hi < out->headers.count; hi++) {
      if (!ci_eq(out->headers.names[hi]->bytes,
                 (u64)out->headers.names[hi]->len, "transfer-encoding"))
        continue;
      // Comma-separated token list; chunked must be a whole token.
      // Every Transfer-Encoding header counts, not just the first.
      Str* te = out->headers.values[hi];
      u64 t = 0;
      while (t < (u64)te->len) {
        u64 te_end = t;
        while (te_end < (u64)te->len && te->bytes[te_end] != ',') te_end++;
        u64 ts = t, tee = te_end;
        while (ts < tee && (te->bytes[ts] == ' ' || te->bytes[ts] == '\t')) ts++;
        while (tee > ts && (te->bytes[tee - 1] == ' ' || te->bytes[tee - 1] == '\t')) tee--;
        if (ci_eq(te->bytes + ts, tee - ts, "chunked")) chunked = 1;
        t = te_end + 1;
      }
    }
    if (!chunked) {
      // Repeated Content-Length headers must agree; differing values
      // are a bad response, never a guess.
      int has_cl = 0;
      u64 cl_value = 0;
      for (i64 hi = 0; hi < out->headers.count; hi++) {
        if (!ci_eq(out->headers.names[hi]->bytes,
                   (u64)out->headers.names[hi]->len, "content-length"))
          continue;
        Str* cl = out->headers.values[hi];
        if (cl->len == 0) continue;
        u64 v = 0; int bad = 0;
        for (i64 q = 0; q < cl->len; q++) {
          char c = cl->bytes[q];
          if (c < '0' || c > '9') { bad = 1; break; }
          // Saturate instead of overflowing; a huge length simply
          // means the body is shorter than promised (an error).
          if (v < (1ULL << 60)) v = v * 10 + (u64)(c - '0');
        }
        if (bad) continue;
        if (has_cl && v != cl_value) goto bad_response;
        has_cl = 1;
        cl_value = v;
      }
      if (has_cl) {
        if (body_len < cl_value) goto bad_response;
        body_len = cl_value; // truncate any extra bytes
      }
      out->body = rt_str_new(body_p, (i64)body_len);
      return 1;
    }
    // Decode chunks strictly: a malformed size line, a size larger
    // than the bytes actually received, or a missing terminator is a
    // bad response error, never a crash or a silent empty success.
    if (alloc_would_oom(body_len + 1)) oom_throw();
    char* decoded = (char*)rt_alloc(body_len + 1);
    u64 on = 0; u64 pos = 0;
    for (;;) {
      if (pos >= body_len) goto bad_response; // no terminating 0 chunk
      u64 size = 0; int digits = 0;
      while (pos < body_len) {
        char c = body_p[pos];
        int digit = -1;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
        if (digit < 0) break;
        digits++;
        if (digits > 32) goto bad_response; // cap hex digits
        // Overflow-checked accumulation (ffffffffffffffff must not wrap).
        if (size > (~0ULL - (u64)digit) / 16) goto bad_response;
        size = size * 16 + (u64)digit;
        pos++;
      }
      if (digits == 0) goto bad_response; // e.g. "ZZZ"
      // Optional spaces, then optional ";extension", then CRLF or LF.
      while (pos < body_len && (body_p[pos] == ' ' || body_p[pos] == '\t')) pos++;
      if (pos < body_len && body_p[pos] == ';') {
        while (pos < body_len && body_p[pos] != '\n') pos++;
      }
      if (pos < body_len && body_p[pos] == '\r') pos++;
      if (pos >= body_len || body_p[pos] != '\n') goto bad_response;
      pos++;
      if (size == 0) {
        // Trailer lines until a blank line or end of body.
        while (pos < body_len) {
          u64 ls = pos;
          while (pos < body_len && body_p[pos] != '\n') pos++;
          if (pos >= body_len) break; // partial trailer then close: accept
          u64 le = pos;
          if (le > ls && body_p[le - 1] == '\r') le--;
          pos++;
          if (le == ls) break; // blank line ends trailers
        }
        break;
      }
      // Subtraction form: size must fit in the bytes remaining.
      if (size > body_len - pos) goto bad_response;
      memcpy(decoded + on, body_p + pos, size);
      on += size; pos += size;
      // Chunk data must be followed by CRLF or LF.
      if (pos < body_len && body_p[pos] == '\r') pos++;
      if (pos >= body_len || body_p[pos] != '\n') goto bad_response;
      pos++;
    }
    out->body = rt_str_new(decoded, (i64)on);
    return 1;
  }
bad_response:
  *err = err_quoted("net: bad response from '", str_from_cstr(u->host));
  return 0;
}

// ---- redirect Location resolution (RFC 3986 section 5) ----

// Remove "." and ".." segments from an absolute path. in[0..len)
// starts with '/'; out must hold len + 1 bytes. Returns the new
// length (always >= 1: an empty result becomes "/").
static u64 remove_dot_segments(const char* in, u64 len, char* out) {
  u64 ip = 0, op = 0;
  while (ip < len) {
    u64 rem = len - ip;
    if (rem >= 3 && bytes_eq(in + ip, "../", 3)) { ip += 3; continue; }
    if (rem >= 2 && bytes_eq(in + ip, "./", 2)) { ip += 2; continue; }
    if (rem >= 3 && bytes_eq(in + ip, "/./", 3)) { ip += 2; continue; }
    if (rem == 2 && bytes_eq(in + ip, "/.", 2)) { out[op++] = '/'; break; }
    if (rem >= 4 && bytes_eq(in + ip, "/../", 4)) {
      ip += 3; // leave the trailing '/' for the next segment
      while (op > 0 && out[op - 1] != '/') op--;
      if (op > 0) op--;
      continue;
    }
    if (rem == 3 && bytes_eq(in + ip, "/..", 3)) {
      while (op > 0 && out[op - 1] != '/') op--;
      if (op > 0) op--;
      out[op++] = '/';
      break;
    }
    if ((rem == 1 && in[ip] == '.') ||
        (rem == 2 && bytes_eq(in + ip, "..", 2))) { ip = len; continue; }
    // Move one whole segment, including its leading '/' if present.
    u64 start = ip;
    if (in[ip] == '/') ip++;
    while (ip < len && in[ip] != '/') ip++;
    memcpy(out + op, in + start, ip - start);
    op += ip - start;
  }
  if (op == 0) out[op++] = '/';
  out[op] = 0;
  return op;
}

// Normalize the path part of a parsed redirect target in place.
static int normalize_url_path(Url* u) {
  u64 plen = cstr_len(u->path);
  u64 q = 0;
  while (q < plen && u->path[q] != '?') q++;
  char tmp[2048];
  u64 n = remove_dot_segments(u->path, q, tmp);
  if (n + (plen - q) >= sizeof(u->path)) return 0;
  memcpy(tmp + n, u->path + q, plen - q);
  tmp[n + (plen - q)] = 0;
  memcpy(u->path, tmp, n + (plen - q) + 1);
  return 1;
}

// Resolve a Location header value against the current URL. Relative
// references ("/path", "path", "../path", "?query", "//host/path")
// follow RFC 3986; only http and https targets are accepted. The
// server's value is never echoed into an error message.
__attribute__((noinline)) static int resolve_redirect(const Url* cur, Str* loc, Url* out, Str** err) {
  const char* p = loc->bytes;
  i64 len = loc->len;
  while (len > 0 && (p[0] == ' ' || p[0] == '\t')) { p++; len--; }
  while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
  for (i64 i = 0; i < len; i++) {
    unsigned char c = (unsigned char)p[i];
    if (c <= 0x20 || c == 0x7f) {
      *err = str_from_cstr("net: invalid redirect location");
      return 0;
    }
  }
  // Fragment is stripped, never sent.
  for (i64 i = 0; i < len; i++)
    if (p[i] == '#') { len = i; break; }
  if (len == 0) { *out = *cur; return 1; } // same URL; the hop cap bounds it
  if (len > 4096) {
    *err = str_from_cstr("net: invalid redirect location");
    return 0;
  }
  // A scheme is present when a ':' follows a valid scheme name before
  // any '/', '?' or '#'.
  i64 colon = -1;
  if ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) {
    for (i64 i = 1; i < len; i++) {
      char c = p[i];
      if (c == ':') { colon = i; break; }
      if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.'))
        break;
    }
  }
  char* cand = (char*)rt_alloc((u64)len + 512);
  u64 cn = 0;
  if (colon > 0) {
    if (!ci_eq(p, (u64)colon, "http") && !ci_eq(p, (u64)colon, "https")) {
      *err = str_from_cstr("net: refusing redirect to unsupported URL scheme");
      return 0;
    }
    cn = append_bytes(cand, cn, p, (u64)len);
  } else {
    cn = append_cstr(cand, cn, cur->tls ? "https:" : "http:");
    if (len >= 2 && p[0] == '/' && p[1] == '/') {
      // Scheme-relative: //host/path keeps the current scheme.
      cn = append_bytes(cand, cn, p, (u64)len);
    } else {
      cn = append_cstr(cand, cn, "//");
      cn = append_cstr(cand, cn, cur->host);
      if (cur->port != (cur->tls ? 443 : 80)) {
        cand[cn++] = ':';
        cn += (u64)fmt_int(cand + cn, cur->port);
      }
      if (p[0] == '/') {
        cn = append_bytes(cand, cn, p, (u64)len);
      } else if (p[0] == '?') {
        // Query-only: keep the current path, replace the query.
        u64 cur_plen = cstr_len(cur->path);
        u64 q = 0;
        while (q < cur_plen && cur->path[q] != '?') q++;
        cn = append_bytes(cand, cn, cur->path, q);
        cn = append_bytes(cand, cn, p, (u64)len);
      } else {
        // Relative path: merge with the current path's directory.
        u64 cur_plen = cstr_len(cur->path);
        u64 q = 0;
        while (q < cur_plen && cur->path[q] != '?') q++;
        u64 dir = q;
        while (dir > 0 && cur->path[dir - 1] != '/') dir--;
        cn = append_bytes(cand, cn, cur->path, dir);
        cn = append_bytes(cand, cn, p, (u64)len);
      }
    }
  }
  cand[cn] = 0;
  if (!parse_url(cand, (i64)cn, out) || !normalize_url_path(out)) {
    *err = str_from_cstr("net: invalid redirect location");
    return 0;
  }
  return 1;
}

static int same_origin(const Url* a, const Url* b) {
  if (a->tls != b->tls || a->port != b->port) return 0;
  u64 n = cstr_len(a->host);
  if (n != cstr_len(b->host)) return 0;
  for (u64 i = 0; i < n; i++) {
    char ca = a->host[i], cb = b->host[i];
    if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
    if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
    if (ca != cb) return 0;
  }
  return 1;
}

static Str* http_request(Str* url, Str* body, int is_post, Map* header_map) {
  g_resp_status = 0;
  g_resp_names = 0;
  g_resp_values = 0;
  g_resp_count = 0;
  Url u;
  if (str_has_nul(url) || !parse_url(url->bytes, url->len, &u)) {
    // Do not echo a URL containing NUL/control bytes into the message.
    if (str_has_nul(url))
      signal_error(str_from_cstr("net: invalid URL (embedded NUL)"));
    else
      signal_error(err_quoted("net: invalid URL '", url));
    return rt_str_new("", 0);
  }
  ReqHeaders hdrs;
  Str* err = 0;
  if (!validate_headers(header_map, &hdrs, &err)) {
    signal_error(err);
    return rt_str_new("", 0);
  }
  // One overall deadline for the whole request, redirect chain
  // included, so a slow-drip server cannot hold it forever by
  // resetting a per-recv timeout with one byte at a time.
  i64 deadline = rt_time_millis() + 30000;
  int redirects = 0;
  for (;;) {
    if (rt_time_millis() > deadline) {
      signal_error(err_quoted("net: request failed for '",
                              str_from_cstr(u.host)));
      return rt_str_new("", 0);
    }
    Hop hop;
#ifdef _WIN32
    if (u.tls) {
      if (!winhttp_hop(&u, body, is_post, &hdrs, deadline, &hop)) {
        signal_error(err_quoted(
            "net: HTTPS request failed (connection or certificate "
            "verification) for '",
            str_from_cstr(u.host)));
        return rt_str_new("", 0);
      }
    } else
#endif
    if (!raw_hop(&u, body, is_post, &hdrs, deadline, &hop, &err)) {
      signal_error(err);
      return rt_str_new("", 0);
    }
    g_resp_status = hop.status;
    g_resp_names = hop.headers.names;
    g_resp_values = hop.headers.values;
    g_resp_count = hop.headers.count;
    int is_redirect = hop.status == 301 || hop.status == 302 ||
                      hop.status == 303 || hop.status == 307 ||
                      hop.status == 308;
    Str* location = is_redirect ? resp_header_first(&hop.headers, "location") : 0;
    if (!location) {
      clear_error();
      return hop.body;
    }
    if (redirects >= 5) {
      signal_error(str_from_cstr("net: too many redirects (max 5)"));
      return rt_str_new("", 0);
    }
    // Heap, not stack: two Url values (2.3 KB each) in one frame
    // would need __chkstk on Windows, which the runtime cannot use.
    Url* next = (Url*)rt_alloc(sizeof(Url));
    if (!resolve_redirect(&u, location, next, &err)) {
      signal_error(err);
      return rt_str_new("", 0);
    }
    // Never follow a redirect that drops TLS: the response (and any
    // credentials still attached) would travel in clear text.
    if (u.tls && !next->tls) {
      signal_error(str_from_cstr("net: refusing redirect from https to http"));
      return rt_str_new("", 0);
    }
    if (!same_origin(&u, next)) headers_strip_sensitive(&hdrs);
    // 303 always becomes a GET; 301/302 turn a POST into a GET (the
    // long-standing browser behavior). 307/308 keep method and body.
    if (is_post && (hop.status == 303 || hop.status == 301 ||
                    hop.status == 302)) {
      is_post = 0;
      body = 0;
      headers_drop_content(&hdrs);
    }
    u = *next;
    redirects++;
  }
}

Str* rt_net_get(Str* url) { return http_request(url, 0, 0, 0); }
Str* rt_net_post(Str* url, Str* body) { return http_request(url, body, 1, 0); }
Str* rt_net_get_headers(Str* url, Map* headers) {
  return http_request(url, 0, 0, headers);
}
Str* rt_net_post_headers(Str* url, Str* body, Map* headers) {
  return http_request(url, body, 1, headers);
}
// Status of the most recent response received (the final hop after
// redirects), or 0 when no response has been received yet.
i64 rt_net_status(void) { return g_resp_status; }
// Value of a header from the most recent response, matched
// case-insensitively; repeated headers are joined with ", " and a
// missing header (or no response yet) gives "".
Str* rt_net_header(Str* name) {
  u64 total = 0;
  i64 found = 0;
  for (i64 i = 0; i < g_resp_count; i++) {
    if (ci_str_eq(g_resp_names[i], name)) {
      total += (u64)g_resp_values[i]->len + (found ? 2 : 0);
      found++;
    }
  }
  if (!found) return rt_str_new("", 0);
  Str* s = (Str*)rt_alloc(8 + total + 1);
  s->len = (i64)total;
  u64 n = 0;
  int first = 1;
  for (i64 i = 0; i < g_resp_count; i++) {
    if (!ci_str_eq(g_resp_names[i], name)) continue;
    if (!first) { s->bytes[n++] = ','; s->bytes[n++] = ' '; }
    first = 0;
    memcpy(s->bytes + n, g_resp_values[i]->bytes,
           (u64)g_resp_values[i]->len);
    n += (u64)g_resp_values[i]->len;
  }
  s->bytes[n] = 0;
  return s;
}
