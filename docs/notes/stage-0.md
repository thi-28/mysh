# Stage 0: Skeleton

## 1. What this stage does

Sets up the project before any shell code exists: the folder layout, a
Makefile with strict compiler flags, a test runner, and CI on Linux and
macOS. `main` returns 0 and does nothing else. Every later stage only adds
code, so a working build and test pipeline comes first.

## 2. System calls used

None in the shell yet. The build does depend on a few ideas worth knowing:

| Item | What it is |
|------|------------|
| `-D_POSIX_C_SOURCE=200809L` | A *feature-test macro*. It tells the C library headers to declare the POSIX.1-2008 API (`getline`, `strdup`, `sigaction`, ...). With `-std=c11` and no such macro, glibc hides everything that is not plain ISO C. |
| `-std=c11 -pedantic` | Reject compiler extensions, so the code builds on both clang (macOS) and gcc (Ubuntu). |
| `-Wall -Wextra -Werror` | Turn warnings on and make each one fail the build. |
| `-fsanitize=address,undefined` | Compile in AddressSanitizer (out-of-bounds, use-after-free, leaks on Linux) and UndefinedBehaviorSanitizer (signed overflow, bad shifts, misaligned pointers). `-fno-sanitize-recover=all` makes the first UB report abort, so a test fails instead of printing a warning. |

## 3. Diagram

```
make ──► build/*.o ──► ./mysh ─────────────► tests/run_tests.sh   (make test)
make asan ──► build/asan/*.o ──► ./mysh-asan ──► tests/run_tests.sh
make valgrind ──► valgrind ./mysh ──► tests/run_tests.sh          (Linux CI)

tests/run_tests.sh, for each test:
   printf INPUT ──stdin──► mysh ──stdout──► $SCRATCH/out ─┐
                                └─stderr──► $SCRATCH/err ─┼─► compare with expected
                                     exit status ─────────┘
```

## 4. Why not the obvious approach?

**Why a separate `build/asan/` directory instead of adding `-fsanitize` to
the normal build?** Sanitized and plain object files must never be linked
together: an object built without ASan does not tell the ASan runtime about
its stack variables, so mixing them gives missed bugs or link errors. A
separate object directory per configuration also means switching between
`make` and `make asan` doesn't rebuild everything each time.

**Why both ASan and Valgrind?** Valgrind does not run on Apple Silicon, so
ASan is the local tool. Valgrind needs no recompilation and catches reads of
uninitialised memory, which ASan does not (that is MSan's job, and MSan is
clang-only on Linux). Running both in CI covers more bugs.

## 5. Interview questions

1. **What does `_POSIX_C_SOURCE` do?**
   It is a feature-test macro read by the system headers. Setting it to
   `200809L` exposes the POSIX.1-2008 functions and hides other extensions,
   which keeps the code portable.

2. **What is the difference between ASan and Valgrind?**
   ASan is compiler instrumentation: it adds checks around every memory
   access at build time and is fast (about 2x slowdown). Valgrind runs the
   unmodified binary on a synthetic CPU and checks every instruction; it is
   much slower (20-50x) but needs no rebuild and also finds uses of
   uninitialised values.

3. **Why make warnings errors?**
   Warnings that are allowed pile up and hide the new ones. In C, many
   warnings (implicit declarations, format mismatches, sign comparisons)
   point to real bugs.

4. **Why does the test runner have a timeout?**
   Shell bugs often show up as hangs, for example a pipe write end left open
   so a reader never sees EOF. Without a timeout, CI would hang until the
   job limit instead of reporting a failing test.

5. **Why does `-MMD -MP` appear in the compile command?**
   `-MMD` makes the compiler write a `.d` file listing the headers each `.c`
   includes; the Makefile includes those files so changing a header rebuilds
   the right objects. `-MP` adds dummy targets so deleting a header doesn't
   break the build.

## 6. Known gaps

- The shell does nothing yet.
- On macOS, ASan's leak checker (LeakSanitizer) is not supported, so leaks
  are only caught on Linux (ASan and Valgrind in CI). Locally you can use
  `leaks --atExit -- ./mysh < script` on macOS.
