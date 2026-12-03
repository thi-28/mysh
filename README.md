# mysh

[![CI](https://github.com/thi-28/mysh/actions/workflows/ci.yml/badge.svg)](https://github.com/thi-28/mysh/actions/workflows/ci.yml)

![mysh demo](docs/demo.gif)

**mysh** is a Unix shell written from scratch in C11, using nothing but
POSIX. It runs programs, pipelines and redirections, has real job control
(process groups, Ctrl-Z, `fg`/`bg`, terminal handoff), handles Ctrl-C the way
bash does, and parses `;`, `&`, `&&`, `||` and `|` with a recursive-descent
parser. It was built in ten small stages, each a few tested commits, and is
checked against bash itself: **68 of 68** comparison command lines produce
the same output and exit status as `bash --norc`. Every test runs on macOS
and Linux, under AddressSanitizer, UndefinedBehaviorSanitizer and Valgrind,
in CI.

## Features

- [x] Interactive prompt (`mysh$ `), scripts on stdin, clean exit on Ctrl-D and `exit [n]`
- [x] Quoting: `'single'`, `"double"` (with `\"` `\\` `\$`), backslash escapes, `"a"'b'c`
- [x] Running programs: `fork` + `execvp` + `waitpid`; bash's exit statuses (127 not found, 126 not executable, 128+N killed by signal N)
- [x] Built-ins: `cd` (`~`, `-`, logical `PWD`/`OLDPWD`), `pwd`, `exit`, `export`, `unset`, `jobs`, `fg`, `bg`
- [x] Expansion at run time: `$VAR`, `${VAR}`, `$?`, `~`
- [x] Redirection: `<`, `>`, `>>`, `2>`, several per command, built-ins included (fds saved and restored)
- [x] Pipelines of any length; no leaked file descriptors (tested in every stage of the pipe)
- [x] Signals: Ctrl-C and Ctrl-\ kill the command, never the shell; race-free with `pselect`
- [x] Job control: `cmd &`, Ctrl-Z, `jobs`, `fg %n`, `bg %n`, `Done` notices, process groups, `tcsetpgrp`
- [x] Lists: `;`, `&`, `&&`, `||` with POSIX precedence; `a && b &` runs in a sub-shell
- [x] Errors in bash's style: `mysh: <context>: <strerror>`, `syntax error near unexpected token`

## Build, run, test

Needs a C11 compiler and `make`. Tested on macOS (Apple Silicon, clang) and
Ubuntu 24.04 / 26.04 (gcc).

```sh
make                 # build ./mysh
./mysh               # interactive
echo 'ls | wc -l' | ./mysh     # or run a script from stdin

make test            # unit + end-to-end + pseudo-terminal tests + bash comparison
make asan            # everything again under AddressSanitizer + UBSan
make valgrind        # everything again under Valgrind (Linux; not on Apple Silicon)
make compare         # just the bash comparison, with its score
make lint            # cppcheck static analysis (if installed)
make clean
```

On Ubuntu: `sudo apt-get install build-essential valgrind cppcheck`. The
interactive tests need `python3` (for its `pty` module) and are skipped
without it.

## What happens when you type `ls | wc -l`

Every system call mysh makes, in order, in an interactive session.

1. **Waiting for input.** The shell prints `mysh$ ` to **stderr**
   (`write(2, ...)`), so `mysh > file` never puts prompts in the file. It keeps
   SIGINT *blocked* and waits with **`pselect(1, {0}, ..., mask)`**, which
   unblocks SIGINT and starts waiting in one atomic step. A Ctrl-C at any
   moment interrupts the wait (`EINTR`) instead of being lost.
2. **Reading the line.** The terminal is in canonical mode: the kernel's tty
   driver handles editing and delivers the line when you press Enter.
   `getline` gets it via **`read(0, ...)`**. stdin is unbuffered, so the shell
   never reads past the line it's about to run.
3. **Tokenizing.** `ls | wc -l` → `[WORD ls] [PIPE] [WORD wc] [WORD -l]`.
   Quotes are resolved here, and each character remembers how it was quoted,
   for expansion later.
4. **Parsing.** Recursive descent:
   `list → and_or → pipeline{ command(ls), command(wc -l) }`.
5. **Creating the pipe.** **`pipe(fds)`** returns fds 3 (read end) and 4 (write end).
6. **Starting `ls`.** **`fork()`**. In the child:
   - **`setpgid(0, 0)`** starts a new process group (the job), and
     **`tcsetpgrp(0, pgid)`** makes it the terminal's foreground group.
   - **`sigaction`** and **`sigprocmask`** put back the signal setup the shell
     started with.
   - **`dup2(4, 1)`** points stdout at the pipe; **`close(3)`** and
     **`close(4)`** drop the originals.
   - **`execvp("ls", ...)`** searches `$PATH`, trying **`execve`** in each
     directory until one succeeds.

   The parent also calls **`setpgid(child, child)`**. Calling it in both
   processes removes the race over which runs first. It then closes the write
   end, **`close(4)`**, and keeps fd 3 for the next stage.
7. **Starting `wc -l`.** **`fork()`**. The child joins the same group, takes
   the terminal, does **`dup2(3, 0)`** and **`close(3)`**, then
   **`execvp("wc", ...)`**. The parent calls **`setpgid`** and **`close(3)`**.
   The shell now holds **no** pipe fds. That matters: `wc` sees end-of-file
   only when *every* write end is closed.
8. **Waiting.** **`tcsetpgrp(0, pgid)`** hands the terminal to the job.
   **`waitpid(ls, WUNTRACED)`** and **`waitpid(wc, WUNTRACED)`** wait. ls
   writes into the pipe and exits. wc's `read` then returns 0 (EOF), and wc
   prints the count straight to the terminal and exits. (With `WUNTRACED`,
   a Ctrl-Z here would come back as "stopped", and the job would go into the
   job table.)
9. **Taking the terminal back.** **`tcsetpgrp(0, shell_pgid)`**. The shell
   ignores SIGTTOU, which the kernel sends when a background group does this.
   **`tcsetattr`** restores the shell's terminal settings. `$?` becomes wc's
   exit status.
10. **Before the next prompt.** **`waitpid(-1, ..., WNOHANG | WUNTRACED)`**
    collects any background job that finished, printing `[1]+  Done ...`.
    Then back to step 1.

## Architecture

```mermaid
flowchart LR
    A["shell.c<br/>REPL: prompt, pselect, getline"] --> B["tokenizer.c<br/>words + operators,<br/>quote marks, offsets"]
    B --> C["parser.c<br/>recursive descent →<br/>list / and_or / pipeline / command"]
    C --> D["exec.c<br/>&&, ||, pipes, fork/exec,<br/>built-ins in the shell"]
    D --> E["expand.c<br/>$VAR ${VAR} $? ~"]
    D --> F["redirect.c<br/>open + dup2,<br/>fd save/restore"]
    D --> G["jobs.c<br/>job table, process groups,<br/>tcsetpgrp, waitpid"]
    D --> H["builtins.c<br/>cd pwd exit export unset"]
    G --> I["signals.c<br/>sigaction, masks,<br/>Ctrl-C flag"]
    A --> G
```

```
 line ─► tokenize ─► parse ─► exec_list
                               │
         ┌─────────────────────┴───────────────────────────┐
         │ for each and_or (in background if it ends in &): │
         │   for each pipeline (if && / || allow it):       │
         │     one built-in?  → run in the shell            │
         │     else           → job: pipe/fork/exec stages  │
         │                      foreground: wait + terminal │
         │                      background: job table       │
         └──────────────────────────────────────────────────┘
```

| Module | Lines | Job |
|--------|------:|-----|
| `shell.c` | 139 | The read-eval loop; prompt; Ctrl-C at the prompt |
| `tokenizer.c` | 238 | Words and operators; quoting; per-character quote marks |
| `parser.c` | 274 | Grammar below; syntax errors at the offending token |
| `expand.c` | 137 | `$VAR`, `${VAR}`, `$?`, `~`; unquoted empty words disappear |
| `exec.c` | 278 | `&&`/`||`, pipes, `fork`/`execvp`, built-ins in the shell, sub-shells |
| `redirect.c` | 144 | `open` + `dup2`; save/restore fds around built-ins |
| `jobs.c` | 616 | Job table, process groups, terminal ownership, waiting, `jobs`/`fg`/`bg` |
| `signals.c` | 163 | Signal dispositions, the blocked-SIGINT design, child restore |
| `builtins.c` | 318 | `cd`, `pwd`, `exit`, `export`, `unset` |
| `status.c`, `util.c` | 111 | `$?`; error printing; allocation helpers |

Grammar (EBNF):

```
list     ::= and_or { ( ';' | '&' ) and_or } [ ';' | '&' ]
and_or   ::= pipeline { ( '&&' | '||' ) pipeline }
pipeline ::= command { '|' command }
command  ::= ( WORD | redirect ) { WORD | redirect }
redirect ::= ( '<' | '>' | '>>' | '2>' ) WORD
```

**Global state is limited to** the last exit status (`$?`), the job table
(with the shell's job-control state), and one `volatile sig_atomic_t` flag
written by the SIGINT handler. A signal handler can't receive a pointer to
anything else. Each is commented where it's declared.

A few design decisions, each one a bug found the hard way:

- **SIGINT stays blocked except inside `pselect`.** The obvious "handler sets
  a flag, check it before `read`" loses a Ctrl-C that lands between the
  check and the `read`. Tests under ASan and Valgrind hit that window.
- **Pipes are created one at a time** and closed in the parent right after
  each `fork`, so the shell holds at most one pipe's fds at any moment. A
  forgotten write end hangs the reader forever; a forgotten read end stops
  `yes | head` from ever getting SIGPIPE. Tests check both.
- **stdin is read unbuffered.** Children share fd 0's file offset with the
  shell. A stdio read-ahead would make `cat` in a script miss lines, or make
  them run twice.

## Testing

| Suite | Count | What it checks |
|-------|------:|----------------|
| Unit tests (`tests/test_*.c`, tiny assert harness) | 109 | tokenizer (49), parser (29), expansion (31) |
| End-to-end (`tests/run_tests.sh`) | 171 | scripts fed to mysh: stdout, stderr and status; most checked against bash; fd-leak checks with a helper that lists its own open fds |
| Interactive (`tests/run_pty_tests.py`) | 21 | mysh on a pseudo-terminal, typing real Ctrl-C, Ctrl-Z, Ctrl-\ and Ctrl-D: job control, signals, terminal handoff |
| Bash comparison (`tests/compare_with_bash.sh`) | **68/68** | command lines across every feature, stdout and exit status identical to `bash --norc` |

All of it runs in GitHub Actions on `ubuntu-latest` and `macos-latest`,
again under ASan + UBSan, again under Valgrind (full leak checking of
every mysh run, the interactive tests included), and `cppcheck` must
report nothing. The
suite is also run locally on Ubuntu 24.04 (bash 5.2) and 26.04 (bash 5.3)
containers with CI's quirks reproduced: SIGPIPE ignored, and extra
inherited fds. For key mechanisms (closing pipe ends, `setpgid`,
`WUNTRACED`, restoring signals in children) I checked that the tests fail
when the code is deliberately broken.

## Known limitations

- No globbing (`*.c`), here-documents (`<<`), `2>&1` / `&>` / numbered fds other than 2
- No `$(...)` / backticks, arithmetic, arrays, `$!`, `$$`, `$#`, positional parameters
- No `if` / `while` / `for` / `case`, functions, `( subshells )`, `{ groups; }`, `!`
- No comments (`#`), aliases, `source`, `trap`, `wait`, `kill %n`, `set` options
- No line editing or history (the terminal's canonical mode does basic editing)
- A trailing `|`, `&&` or `||` is a syntax error (bash reads a continuation line)
- `VAR=value cmd` (assignment prefixes) isn't supported; use `export`

## Project layout

```
src/        the shell (one .c/.h pair per module, main.c)
tests/      unit tests, run_tests.sh, run_pty_tests.py, compare_with_bash.sh,
            fixtures/, and two helpers: fdcheck (lists open fds),
            sigdfl (runs a command with SIGPIPE at its default)
docs/       demo.gif
```

## License

MIT. See [LICENSE](LICENSE).
