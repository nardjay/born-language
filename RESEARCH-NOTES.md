# Born research notes (checked 2027-01-01)

What modern languages/developers value now, and what it means for Born.
Xay asked Kathlea to research and stay updated before Born 1.3.

## Findings

1. **AI authorship is now a design factor.** 84% of Stack Overflow
   2025 respondents use or plan to use AI tools, about half daily.
   Clear types, clear errors, and simple grammar help AI write correct
   code. Born angle: keep syntax small and regular, spec readable by
   a fresh AI, error messages exact.
   Source: https://stackoverflow.co/company/press/archive/stack-overflow-2025-developer-survey

2. **Formatter + machine-readable diagnostics are the new floor.**
   Serious systems languages ship a canonical formatter and JSON
   diagnostics (gofmt, rustfmt, zig fmt). AI fix loops use them.
   Born angle: add `born fmt` and a JSON error output mode.
   Source: https://robertguss.github.io/mo-lang/research/concepts/plang-landscape-2026

3. **Explicit error handling wins.** Rust's Result forces handling
   the unhappy path; modern design moves away from hidden exceptions
   and silent failure. Born angle: clean error handling that fits
   Born syntax, no bloat, library failures must not be silent.
   Source: https://www.brief-stack.com/posts/top-5-programming-language-trends-2026

4. **Compile speed still matters at the top.** TypeScript rewrote its
   compiler in Go for speed; Roc measures builds in milliseconds and
   sits within single-digit percent of C/Rust on real projects.
   Born angle: protect the 4ms compile, keep closing the fib gap,
   publish honest benchmarks.
   Sources: https://robertguss.github.io/mo-lang/research/concepts/plang-landscape-2026
   and https://www.grep.tips/articles/roc-0-1-0-eight-years-in-the-making

5. **Tooling in one binary.** New languages ship fmt/build/test/doc
   in one tool from day one. Born angle: `born build/check/fmt/test`
   in the single born.exe, no extra installs.
   Source: https://robertguss.github.io/mo-lang/research/concepts/plang-landscape-2026

6. **Mainstream stays mainstream.** JavaScript, Python, TypeScript,
   SQL dominate usage; docs and ecosystem decide adoption as much as
   syntax. Born angle: tutorial + examples + spec quality matter;
   do not copy their bloat.
   Source: https://dev.to/adilsoukaini/stack-overflow-developer-survey-2025-takeaways-for-founders-3cio

## Born 1.3 decisions from this research

- Multi-file programs (modules) — needed for real programs and
  later self-hosting.
- Clean explicit error handling in Born style.
- HTTPS in net — real APIs need it.
- String tools: split, trim, contains, replace, upper/lower, starts/ends.
- `born fmt` formatter + JSON diagnostics mode for AI/tooling.
- Tutorial for humans and AI, updated spec/examples.
- No Mac, no Android (Xay). Windows + Linux x86-64 only.
- Speed must not regress: benchmarks re-run, honest numbers.
