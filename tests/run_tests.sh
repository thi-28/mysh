#!/usr/bin/env bash
#
# End-to-end tests for mysh.
#
# Each test feeds a script to mysh on stdin (so mysh runs non-interactively)
# and checks stdout, stderr and the exit status. Tests run inside a fresh
# scratch directory that holds a copy of tests/fixtures/.
#
#   check      NAME INPUT WANT_STDOUT [WANT_STATUS] [WANT_STDERR]
#              WANT_STATUS defaults to 0. If WANT_STDERR is omitted, stderr
#              must be empty (this is how sanitizer reports are caught);
#              pass '*' to ignore stderr.
#   check_bash NAME INPUT
#              run INPUT through mysh and bash, compare stdout and status.
#
# Prefix a call with NO_EOL=1 to send INPUT without a trailing newline.
# Prefix check_bash with SQUEEZE=1 to compare stdout with runs of spaces
# squeezed to one: bash 5.3 widened the status column of `jobs` (27
# characters, 24 before), so only the content is compared with bash; mysh's
# exact layout is pinned by `check` tests.
#
# Environment:
#   MYSH          path to the binary under test (default ./mysh)
#   MYSH_WRAP     command prefix, e.g. "valgrind --error-exitcode=99"
#   TEST_TIMEOUT  seconds before a hung test is killed (default 10)
#   FDCHECK       path to the fdcheck helper (tests can run it as $FDCHECK)
#
# Usage: tests/run_tests.sh [NAME_FILTER]

set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
MYSH=${MYSH:-./mysh}
MYSH_BIN="$(cd "$(dirname "$MYSH")" && pwd)/$(basename "$MYSH")"
MYSH_WRAP=${MYSH_WRAP:-}
TEST_TIMEOUT=${TEST_TIMEOUT:-10}
BASH_BIN=${BASH_BIN:-bash}
FILTER=${1:-}

if [ ! -x "$MYSH_BIN" ]; then
    echo "run_tests: $MYSH_BIN is not executable (run make first)" >&2
    exit 2
fi

SCRATCH=$(mktemp -d "${TMPDIR:-/tmp}/mysh-tests.XXXXXX")
trap 'rm -rf "$SCRATCH"' EXIT
WORK=$SCRATCH/work

# A predictable environment, identical for mysh and bash.
export HOME=$SCRATCH/home
export LC_ALL=C
export FDCHECK=${FDCHECK:-$ROOT/build/tools/fdcheck}
# How long tests wait for a background job to finish (there's no `wait`
# built-in). Slow builds (ASan, Valgrind) raise it through the Makefile.
SETTLE=${BG_SETTLE:-0.5}
unset OLDPWD CDPATH
mkdir -p "$HOME"

# Close every fd above 2 that this script inherited. CI runners leave some
# open (e.g. 142 and 145 on GitHub's Ubuntu image), and programs started by
# mysh inherit them just as they would from bash, so the fd-leak tests would
# report fds that mysh never opened. fdcheck lists them for us.
if [ -x "$FDCHECK" ]; then
    for fd in $("$FDCHECK"); do
        if [ "$fd" -gt 2 ]; then
            eval "exec $fd<&-"
        fi
    done
fi

pass=0
fail=0

should_run() {
    [ -z "$FILTER" ] || [[ "$1" == *"$FILTER"* ]]
}

write_input() {
    if [ "${NO_EOL:-0}" = 1 ]; then
        printf '%s' "$1" >"$SCRATCH/in"
    else
        printf '%s\n' "$1" >"$SCRATCH/in"
    fi
}

fresh_workdir() {
    rm -rf "$WORK"
    mkdir -p "$WORK"
    if [ -d "$ROOT/tests/fixtures" ]; then
        cp -Rp "$ROOT/tests/fixtures/." "$WORK/"
    fi
}

# run_capture CMD...: run CMD in $WORK with stdin from $SCRATCH/in, saving
# stdout/stderr to $SCRATCH/out and $SCRATCH/err. Sets RUN_STATUS. A command
# that outlives TEST_TIMEOUT is killed and gets status "timeout".
run_capture() {
    (cd "$WORK" && exec "$@" <"$SCRATCH/in" >"$SCRATCH/out" 2>"$SCRATCH/err") &
    local pid=$! ticks=0 limit=$((TEST_TIMEOUT * 20))
    while kill -0 "$pid" 2>/dev/null; do
        sleep 0.05
        ticks=$((ticks + 1))
        if [ "$ticks" -ge "$limit" ]; then
            kill -KILL "$pid" 2>/dev/null
            wait "$pid" 2>/dev/null
            RUN_STATUS=timeout
            return
        fi
    done
    wait "$pid"
    RUN_STATUS=$?
}

report_failure() {
    local name=$1 input=$2
    shift 2
    fail=$((fail + 1))
    echo "FAIL: $name"
    echo "  input:"
    printf '%s\n' "$input" | sed 's/^/    | /'
    printf '%s\n' "$@" | sed 's/^/  /'
}

check() {
    local name=$1 input=$2 want_out=$3 want_status=${4:-0}
    local check_err=0 want_err=
    if [ $# -ge 5 ]; then
        want_err=$5
        [ "$want_err" = "*" ] || check_err=1
    else
        check_err=1
    fi
    should_run "$name" || return 0

    fresh_workdir
    write_input "$input"
    # shellcheck disable=SC2086  # MYSH_WRAP is intentionally word-split
    run_capture $MYSH_WRAP "$MYSH_BIN"
    local got_out got_err
    got_out=$(cat "$SCRATCH/out")
    got_err=$(cat "$SCRATCH/err")

    if [ "$got_out" == "$want_out" ] && [ "$RUN_STATUS" == "$want_status" ] &&
        { [ "$check_err" = 0 ] || [ "$got_err" == "$want_err" ]; }; then
        pass=$((pass + 1))
    else
        report_failure "$name" "$input" \
            "stdout want: $(printf '%q' "$want_out")" \
            "stdout got:  $(printf '%q' "$got_out")" \
            "status want: $want_status  got: $RUN_STATUS" \
            "stderr want: $(printf '%q' "$want_err")" \
            "stderr got:  $(printf '%q' "$got_err")"
    fi
}

check_bash() {
    local name=$1 input=$2
    should_run "$name" || return 0

    write_input "$input"
    fresh_workdir
    run_capture "$BASH_BIN" --norc
    local bash_out bash_status=$RUN_STATUS
    bash_out=$(cat "$SCRATCH/out")

    fresh_workdir
    # shellcheck disable=SC2086
    run_capture $MYSH_WRAP "$MYSH_BIN"
    local got_out got_err
    got_out=$(cat "$SCRATCH/out")
    got_err=$(cat "$SCRATCH/err")

    if [ "${SQUEEZE:-0}" = 1 ]; then
        bash_out=$(printf '%s' "$bash_out" | tr -s ' ')
        got_out=$(printf '%s' "$got_out" | tr -s ' ')
    fi
    if [ "$got_out" == "$bash_out" ] && [ "$RUN_STATUS" == "$bash_status" ]; then
        pass=$((pass + 1))
    else
        report_failure "$name (vs bash)" "$input" \
            "stdout bash: $(printf '%q' "$bash_out")" \
            "stdout mysh: $(printf '%q' "$got_out")" \
            "status bash: $bash_status  mysh: $RUN_STATUS" \
            "stderr mysh: $(printf '%q' "$got_err")"
    fi
}

# ---------------------------------------------------------------- stage 0
check "stage0: empty input exits 0" "" ""

# ---------------------------------------------------------------- stage 1
check "stage1: no prompt when stdin is not a tty" "echo hello" "hello"
check "stage1: reads several lines" $'echo one\necho two\necho three' $'one\ntwo\nthree'
check "stage1: blank and space-only lines ignored" $'\n   \n\t\necho a\n\n' "a"
check "stage1: exit stops reading" $'echo a\nexit\necho b' "a"
check "stage1: exit with surrounding spaces" $'  exit  \necho b' ""
check "stage1: exitx is not exit" $'exitx\nexit' "" 127 "mysh: exitx: command not found"
NO_EOL=1 check "stage1: last line without newline" $'echo a\necho b' $'a\nb'
NO_EOL=1 check "stage1: completely empty stdin" "" ""
LONG=$(printf 'x%.0s' $(seq 1 5000))
check "stage1: long line" "echo $LONG" "$LONG"

# ---------------------------------------------------------------- stage 2
check "stage2: quotes are removed before exec" "echo 'a  b' \"c\"d" "a  b cd"
check "stage2: adjacent quotes join" "echo \"a\"'b'c" "abc"
check "stage2: unterminated quote is a syntax error, not a crash" \
    $'echo "oops\necho after' "after" 0 "mysh: syntax error: unterminated double quote"
check "stage2: syntax error on last line sets status 2" \
    "echo 'oops" "" 2 "mysh: syntax error: unterminated single quote"

# ---------------------------------------------------------------- stage 3
check_bash "stage3: echo hello world" "echo hello world"
check_bash "stage3: ls -l" "ls -l"
check_bash "stage3: arguments with spaces" "printf '<%s>\\n' 'a b' c ''"
check "stage3: command not found" "nonexistent_cmd_xyz" "" 127 \
    "mysh: nonexistent_cmd_xyz: command not found"
check_bash "stage3: command not found status matches bash" "nonexistent_cmd_xyz"
check "stage3: missing path" "./nope" "" 127 "mysh: ./nope: No such file or directory"
check_bash "stage3: missing path status matches bash" "./nope"
check "stage3: not executable" "./not_executable.sh" "" 126 \
    "mysh: ./not_executable.sh: Permission denied"
check_bash "stage3: not executable status matches bash" "./not_executable.sh"
check "stage3: directory is not executable" "./subdir" "" 126 "*"
check "stage3: empty command name" "''" "" 127 "mysh: : command not found"
check_bash "stage3: exit code of last command" "sh -c 'exit 42'"
check_bash "stage3: false" "false"
check_bash "stage3: status is from the last command only" $'false\ntrue'
check_bash "stage3: killed by signal is 128+N" "sh -c 'kill -TERM \$\$'"
check "stage3: killed by SIGKILL is 137" "sh -c 'kill -KILL \$\$'" "" 137
check_bash "stage3: shell keeps going after failures" $'nope1\nfalse\necho still here'
check_bash "stage3: absolute path" "/bin/echo abs"
check_bash "stage3: a child reading stdin gets the rest of the script" $'cat\necho never runs'

# ---------------------------------------------------------------- stage 4
check_bash "stage4: cd /tmp; pwd" "cd /tmp; pwd"
check_bash "stage4: export then expand" 'export X=1; echo $X'
check_bash "stage4: false; echo \$?" 'false; echo $?'
check_bash "stage4: \$? after command not found" 'nonexistent_cmd; echo $?'
check_bash "stage4: exit 3" "exit 3"
check_bash "stage4: exit stops the rest of the line" "exit 3; echo no"
check_bash "stage4: exit with no argument uses last status" "false; exit"
check_bash "stage4: exit 256 wraps to 0" "exit 256"
check_bash "stage4: exit -1 is 255" "exit -1"
check "stage4: exit with non-number" "exit abc" "" 2 \
    "mysh: exit: abc: numeric argument required"
check "stage4: exit with too many arguments does not exit" $'exit 1 2\necho still here' \
    "still here" 0 "mysh: exit: too many arguments"
check_bash "stage4: cd with no argument goes HOME" "cd; pwd"
check_bash "stage4: cd ~" "cd ~; pwd"
check_bash "stage4: cd - goes back and prints" "cd /tmp; cd /; cd -; pwd"
check_bash "stage4: cd updates PWD and OLDPWD" 'cd subdir; echo $PWD; echo $OLDPWD'
check_bash "stage4: cd .. is logical" "cd subdir; cd ..; pwd"
check_bash "stage4: cd into a missing dir fails" 'cd /nonexistent; echo $?; pwd'
check "stage4: cd error message" "cd /nonexistent" "" 1 \
    "mysh: cd: /nonexistent: No such file or directory"
check "stage4: cd - without OLDPWD" "cd -" "" 1 "mysh: cd: OLDPWD not set"
check "stage4: cd without HOME" "unset HOME; cd" "" 1 "mysh: cd: HOME not set"
check "stage4: cd with too many arguments" "cd a b" "" 1 "mysh: cd: too many arguments"
check_bash "stage4: cd changes where commands run" "cd subdir; cat file.txt"
check_bash "stage4: unset" 'export A=x; unset A; echo "[$A]"'
check "stage4: export invalid name" "export 1X=2" "" 1 \
    "mysh: export: \`1X=2': not a valid identifier"
check "stage4: unset invalid name" "unset a-b" "" 1 \
    "mysh: unset: \`a-b': not a valid identifier"
check_bash "stage4: exported variables reach children" "export X=from_parent; sh -c 'echo \$X'"
check_bash "stage4: quoting controls expansion" 'echo '"'"'$HOME'"'"' "$HOME" \$HOME "\$HOME"'
check_bash "stage4: unquoted empty expansion is dropped" 'printf "[%s]" $UNSET_VAR x "$UNSET_VAR" y; echo'
check_bash "stage4: braces" 'export N=ab; echo ${N}c $Nc'
check_bash "stage4: variable inside double quotes" 'export X=hello; echo "$X world"'
check_bash "stage4: tilde" 'echo ~ ~/x "~" a~'
check_bash "stage4: dollar that is not a variable" 'echo $ a$ "$"'
check_bash "stage4: \$? is read when the command runs" 'true; false; echo $?; echo $?'
check_bash "stage4: pwd" "pwd"

# ---------------------------------------------------------------- stage 5
check_bash "stage5: sort < in > out" "sort < fruits.txt > out; cat out"
check_bash "stage5: >> appends" "echo a >> log; echo a >> log; cat log"
check_bash "stage5: ls nope 2> err" 'ls nope 2> err; echo "status $?"; cat err'
check_bash "stage5: > truncates" "echo first > out; echo second > out; cat out"
check_bash "stage5: redirect before the command" "< fruits.txt sort"
check_bash "stage5: no spaces" "sort>out<fruits.txt; cat out"
check_bash "stage5: last of several > wins" "echo x > a > b; cat a; echo -; cat b"
check_bash "stage5: > alone creates the file" "> empty; ls empty; cat empty"
check_bash "stage5: target from a variable" 'export F=name.txt; echo x > $F; cat name.txt'
check_bash "stage5: quoted target with a space" 'echo x > "my file"; cat "my file"'
check_bash "stage5: created with mode 0644" "echo x > f; find f -perm 644"
check_bash "stage5: stdout and stderr to different files" \
    'ls fruits.txt nope > out 2> err; cat out; cat err'
check "stage5: missing input file" $'cat < missing\necho "status $?"' "status 1" 0 \
    "mysh: missing: No such file or directory"
check_bash "stage5: missing input does not run the command" 'echo hi < missing; echo $?'
check "stage5: output to a directory" "echo x > subdir" "" 1 "mysh: subdir: Is a directory"
check "stage5: missing target is a syntax error" "echo >" "" 2 \
    "mysh: syntax error near unexpected token \`newline'"
check "stage5: empty expansion is an ambiguous redirect" 'echo x > $UNSET_VAR' "" 1 \
    'mysh: $UNSET_VAR: ambiguous redirect'
check_bash "stage5: built-in output redirected" "pwd > p; cat p"
check_bash "stage5: built-in redirect does not stick" "pwd > p; echo after; cat p"
check "stage5: built-in stderr redirected" "cd /nope 2> err; cat err" \
    "mysh: cd: /nope: No such file or directory"
check_bash "stage5: built-in with failed redirect" 'pwd > /nonexistent/x; echo "status $?"'
check_bash "stage5: exit with a redirect still exits" "exit 4 > out; echo no"
check "stage5: no fds leak into commands" "\$FDCHECK" "0 1 2"
check "stage5: no fds leak after built-in redirects" \
    $'pwd > a; cd . 2> b; export X=1 > c\n$FDCHECK' "0 1 2"
check "stage5: redirected command sees only 0 1 2" \
    '$FDCHECK < fruits.txt > out 2> err; cat out' "0 1 2"

# ---------------------------------------------------------------- stage 6
check_bash "stage6: cat | grep | wc -l" "cat fruits.txt | grep a | wc -l"
check_bash "stage6: yes | head -3 terminates" "yes | head -3"
check_bash "stage6: five stages" "cat fruits.txt | sort | uniq | tr a-z A-Z | head -2"
check_bash "stage6: no spaces around |" "echo abc|tr a-z A-Z"
check_bash "stage6: more data than a pipe buffer holds" "yes | head -100000 | wc -l"
check_bash "stage6: status is the last command's (fail)" 'true | false; echo $?'
check_bash "stage6: status is the last command's (ok)" 'false | true; echo $?'
check_bash "stage6: last command killed by a signal" "echo x | sh -c 'kill -TERM \$\$'"
check_bash "stage6: reader exits early, writer gets SIGPIPE" 'yes | true; echo $?'
check_bash "stage6: < on the first stage" "sort < fruits.txt | uniq -c"
check_bash "stage6: > on the last stage" "cat fruits.txt | sort > out; cat out"
check_bash "stage6: > in the middle wins over the pipe" 'echo hi > f | cat; echo "[$?]"; cat f'
check_bash "stage6: 2> inside a pipeline" 'ls nope 2> err | cat; cat err'
check_bash "stage6: stderr bypasses the pipe" 'ls nope fruits.txt 2>/dev/null | wc -l'
check_bash "stage6: built-in feeds a pipe" "pwd | cat"
check_bash "stage6: cd in a pipeline does not change the shell" "cd / | cat; pwd"
check_bash "stage6: exit in a pipeline does not end the shell" 'exit 3 | cat; echo "still here $?"'
check_bash "stage6: export in a pipeline does not stick" 'export Y=1 | cat; echo "[$Y]"'
check_bash "stage6: variables expand in every stage" 'export W=a; echo $W | tr $W b'
check_bash "stage6: pipelines in a ; list" "echo one | cat; echo two | cat"
check_bash "stage6: redirect-only stage" '> made | echo x; ls made'
check "stage6: command not found mid-pipeline" 'nosuchcmd | cat; echo $?' "0" 0 \
    "mysh: nosuchcmd: command not found"
check "stage6: command not found at the end" 'echo a | nosuchcmd; echo $?' "127" 0 \
    "mysh: nosuchcmd: command not found"
check "stage6: leading | is a syntax error" "| ls" "" 2 \
    "mysh: syntax error near unexpected token \`|'"
check "stage6: trailing | is a syntax error" "ls |" "" 2 \
    "mysh: syntax error near unexpected token \`newline'"
check "stage6: empty stage is a syntax error" "ls | | wc" "" 2 \
    "mysh: syntax error near unexpected token \`|'"
# Leaked pipe fds: every stage, and every command after a pipeline,
# must see only 0 1 2. (A leaked write end would also make cat hang.)
check "stage6: first stage sees only 0 1 2" '$FDCHECK | cat' "0 1 2"
check "stage6: middle stage sees only 0 1 2" 'echo | $FDCHECK | cat' "0 1 2"
check "stage6: last stage sees only 0 1 2" 'echo | true | $FDCHECK' "0 1 2"
check "stage6: no fds leak out of a pipeline" \
    $'yes | head -1 | cat > /dev/null; true | true | true\n$FDCHECK' "0 1 2"
check "stage6: no fds leak with redirects in stages" \
    '$FDCHECK < fruits.txt | cat > out 2> err; cat out' "0 1 2"

# ---------------------------------------------------------------- stage 7
# Ctrl-C itself is tested on a pseudo-terminal by tests/run_pty_tests.py.
# Here mysh is not interactive, so like bash it must leave every signal
# disposition as it found it, for itself and for the commands it runs.
check_bash "stage7: script passes SIGINT disposition on" "sh -c 'kill -INT \$\$'; echo \$?"
check_bash "stage7: script passes SIGQUIT disposition on" "sh -c 'kill -QUIT \$\$'; echo \$?"
check_bash "stage7: SIGTERM still kills a child" "sh -c 'kill -TERM \$\$'; echo \$?"

# ---------------------------------------------------------------- stage 8
# Job control itself (process groups, Ctrl-Z, fg, bg) needs a terminal and
# is tested in tests/run_pty_tests.py. A script still has `&` and `jobs`.
SQUEEZE=1 check_bash "stage8: jobs lists background jobs" $'sleep 1 &\nsleep 1 & sleep 1 &\njobs'
SQUEEZE=1 check_bash "stage8: a finished job is shown once" $'true &\nsleep '"$SETTLE"$'\njobs\njobs'
SQUEEZE=1 check_bash "stage8: Exit N for a failed job" $'false &\nsleep '"$SETTLE"$'\njobs'
check_bash "stage8: \$? after & is 0" 'false & echo $?'
SQUEEZE=1 check_bash "stage8: job numbers restart when the table empties" \
    $'true &\nsleep '"$SETTLE"$'\njobs\ntrue &\nsleep '"$SETTLE"$'\njobs'
check_bash "stage8: background output arrives" $'echo hi &\nsleep '"$SETTLE"$''
SQUEEZE=1 check_bash "stage8: background pipeline" $'echo abc | tr a-z A-Z &\nsleep '"$SETTLE"$'; jobs'
SQUEEZE=1 check_bash "stage8: job text is shown as typed" $'sleep \'1\'  &\njobs'
SQUEEZE=1 check_bash "stage8: & then more commands on the line" $'sleep 1 & echo next; jobs'
check_bash "stage8: background job reads /dev/null, not the script" \
    $'cat &\nsleep '"$SETTLE"$'\necho next'
check_bash "stage8: background built-in runs in a child" $'cd / &\nsleep '"$SETTLE"$'; pwd'
check "stage8: jobs layout (bash 5.2 and older)" $'sleep 5 & sleep 5 &\ntrue &\nsleep '"$SETTLE"$'\njobs' \
    $'[1]   Running                 sleep 5 &\n[2]-  Running                 sleep 5 &\n[3]+  Done                    true'
check "stage8: fg without job control" "fg" "" 1 "mysh: fg: no job control"
check "stage8: bg without job control" "bg" "" 1 "mysh: bg: no job control"
check "stage8: & alone is a syntax error" "&" "" 2 \
    "mysh: syntax error near unexpected token \`&'"
check "stage8: & ; is a syntax error" "sleep 1 & ;" "" 2 \
    "mysh: syntax error near unexpected token \`;'"
check "stage8: background job sees only 0 1 2" $'$FDCHECK &\nsleep '"$SETTLE"$'' "0 1 2"

# ---------------------------------------------------------------- stage 9
check_bash "stage9: false && echo no || echo yes" "false && echo no || echo yes"
check_bash "stage9: cd /nope || echo failed" "cd /nope || echo failed"
check_bash "stage9: && chain runs while successful" "true && echo a && echo b"
check_bash "stage9: || chain stops at the first success" "false || false || echo c || echo d"
check_bash "stage9: skipped || keeps the status" 'true || echo never; echo $?'
check_bash "stage9: skipped && keeps the status" 'false && echo never; echo $?'
check_bash "stage9: \$? between pipelines" 'false || echo $?'
check_bash "stage9: \$? after a skipped command" 'false && echo x || echo $?'
check_bash "stage9: left to right, equal precedence" "true || echo a && echo b"
check_bash "stage9: long mixed chain" "false && echo a || echo b && echo c || echo d"
check_bash "stage9: pipelines inside" 'echo abc | grep -q b && echo found; echo abc | grep -q z || echo missing'
check_bash "stage9: pipeline status decides" "false | true && echo ran"
check_bash "stage9: no spaces" "true&&echo ok||echo no"
check_bash "stage9: with ; lists" "false && echo a; echo b"
check_bash "stage9: built-ins run in the shell" "cd / && pwd"
check_bash "stage9: built-in status" "export 1x 2>/dev/null || echo bad name"
check_bash "stage9: exit inside stops everything" "true && exit 3; echo no"
check_bash "stage9: exit status after skipped exit" "false && exit 3; echo yes"
check_bash "stage9: redirects inside" 'false > f || cat f; echo "[$?]"; ls f'
check_bash "stage9: command not found then ||" "nosuchcmd 2>/dev/null || echo fallback"
check_bash "stage9: background and_or" $'sleep 0.2 && echo later &\necho first; sleep '"$SETTLE"$''
SQUEEZE=1 check_bash "stage9: background and_or in jobs" $'sleep 1 && true &\njobs'
SQUEEZE=1 check_bash "stage9: background and_or status" $'false || exit 4 &\nsleep '"$SETTLE"$'; jobs'
check_bash "stage9: & applies to the whole and_or" $'true && cd / &\nsleep '"$SETTLE"$'; pwd'
check "stage9: leading && is a syntax error" "&& ls" "" 2 \
    "mysh: syntax error near unexpected token \`&&'"
check "stage9: trailing || is a syntax error" "ls ||" "" 2 \
    "mysh: syntax error near unexpected token \`newline'"
check "stage9: && || is a syntax error" "ls && || wc" "" 2 \
    "mysh: syntax error near unexpected token \`||'"
check "stage9: background sub-shell sees only 0 1 2" \
    $'true && $FDCHECK &\nsleep '"$SETTLE"$'' "0 1 2"

echo "e2e: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
