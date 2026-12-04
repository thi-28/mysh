#!/usr/bin/env bash
#
# compare_with_bash.sh - run command lines through mysh and `bash --norc`
# and compare what they print on stdout and their exit status.
#
# Each case is a small script fed on stdin to both shells, in a fresh copy
# of tests/fixtures/ with the same environment. stderr is not compared:
# error messages say "mysh:" instead of "bash: line 1:".
#
# Environment: MYSH (default ./mysh), TEST_TIMEOUT (seconds, default 10),
# BG_SETTLE (seconds to let background jobs finish, default 0.5).
# Usage: tests/compare_with_bash.sh [-v]     (-v: also list passing cases)

set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
MYSH_BIN=${MYSH:-$ROOT/mysh}
case $MYSH_BIN in /*) ;; *) MYSH_BIN=$PWD/$MYSH_BIN ;; esac
BASH_BIN=$(command -v bash)
TEST_TIMEOUT=${TEST_TIMEOUT:-10}
SETTLE=${BG_SETTLE:-0.5} # wait for background jobs (raised for slow builds)
VERBOSE=0
[ "${1:-}" = "-v" ] && VERBOSE=1

SCRATCH=$(mktemp -d "${TMPDIR:-/tmp}/mysh-compare.XXXXXX")
trap 'rm -rf "$SCRATCH"' EXIT

export HOME=$SCRATCH/home LC_ALL=C
unset OLDPWD CDPATH
mkdir -p "$HOME"

# ------------------------------------------------------------------ cases
# One command line (or a few lines) per entry, grouped by stage.
CASES=(
    # basics (stage 1-3)
    'echo hello world'
    'echo   spaced    out   words'
    "printf '%s\n' a b c"
    '/bin/echo absolute path'
    'true'
    'false'
    'nonexistent_command_xyz'
    './not_executable.sh'
    "sh -c 'exit 7'"
    "sh -c 'kill -TERM \$\$'"
    # quoting (stage 2)
    "echo 'single \$HOME quoted'"
    'echo "double $HOME quoted"'
    "echo \"a\"'b'c"
    'echo \$HOME \"x\" a\ b'
    "printf '[%s]\n' '' \"\" x"
    "echo \"it's\" 'say \"hi\"'"
    # variables and expansion (stage 4)
    'export A=1 B=two; echo $A-$B'
    'echo ${HOME}/x ~ ~/y "~"'
    'echo $UNSET_VAR_XYZ end'
    'export X=; printf "[%s]" $X "$X"; echo'
    'false; echo $?; true; echo $?'
    'export P=abc; export Q=$P; echo $Q'
    'export N=5; unset N; echo "[$N]"'
    # cd, pwd, exit (stage 4)
    'cd /; pwd'
    'cd subdir; pwd; cd ..; pwd'
    'cd /tmp; cd /; cd -'
    'cd /nonexistent; echo $?'
    'cd; pwd'
    'exit 3'
    $'echo before\nexit 2\necho after'
    'false; exit'
    'exit 256'
    # redirection (stage 5)
    'sort < fruits.txt'
    'sort < fruits.txt > s; cat s'
    'echo one > f; echo two >> f; cat f'
    'ls nope 2> e; echo $?; wc -l < e'
    'cat < missing_file; echo $?'
    '> made; ls made'
    'echo x > a > b; cat a b'
    'sort<fruits.txt>o;cat o'
    'pwd > p; cat p'
    # pipelines (stage 6)
    'cat fruits.txt | sort | uniq -c'
    'yes | head -3'
    'seq 1 1000 | tail -1'
    'cat fruits.txt | grep a | wc -l'
    'echo abc | tr a-z A-Z | sed s/B/-/'
    'false | true; echo $?'
    'true | false; echo $?'
    'ls nope 2>/dev/null | wc -l'
    'cd / | pwd'
    'yes | head -100000 | wc -l'
    'cat fruits.txt | sort -r | head -2 | tail -1'
    # lists (stage 9)
    'false && echo no || echo yes'
    'cd /nope 2>/dev/null || echo failed'
    'true && echo a && false && echo b; echo $?'
    'false || true && echo c'
    'grep -q apple fruits.txt && echo has apple'
    'export Z=1 && echo $Z'
    'false && echo x || echo $?'
    # background jobs (stage 8)
    $'echo bg &\nsleep '"$SETTLE"
    'false & echo $?'
    $'true && echo chain &\nsleep '"$SETTLE"
    # scripts of several lines
    $'echo line1\necho line2\nfalse\necho $?'
    $'cat\necho never printed by the shell'
    # syntax errors: status 2, nothing on stdout
    "echo 'unterminated"
    '| ls'
    'ls &&'
    'echo >'
)

# ------------------------------------------------------------- the runner

# run SHELL INPUT_FILE: run in a fresh workdir; sets OUT and STATUS.
run() {
    local work=$SCRATCH/work
    rm -rf "$work"
    mkdir -p "$work"
    cp -Rp "$ROOT/tests/fixtures/." "$work/"
    (cd "$work" && exec "$1" "${@:3}" <"$2" >"$SCRATCH/out" 2>/dev/null) &
    local pid=$! ticks=0
    while kill -0 "$pid" 2>/dev/null; do
        sleep 0.05
        ticks=$((ticks + 1))
        if [ "$ticks" -ge $((TEST_TIMEOUT * 20)) ]; then
            kill -KILL "$pid" 2>/dev/null
            wait "$pid" 2>/dev/null
            STATUS=timeout
            OUT=$(cat "$SCRATCH/out")
            return
        fi
    done
    wait "$pid"
    STATUS=$?
    OUT=$(cat "$SCRATCH/out")
}

pass=0
total=0
for input in "${CASES[@]}"; do
    total=$((total + 1))
    printf '%s\n' "$input" >"$SCRATCH/in"
    run "$BASH_BIN" "$SCRATCH/in" --norc
    bash_out=$OUT bash_status=$STATUS
    run "$MYSH_BIN" "$SCRATCH/in"
    if [ "$OUT" == "$bash_out" ] && [ "$STATUS" == "$bash_status" ]; then
        pass=$((pass + 1))
        [ "$VERBOSE" = 1 ] && printf 'ok    %s\n' "${input//$'\n'/ \\n }"
    else
        printf 'DIFF  %s\n' "${input//$'\n'/ \\n }"
        printf '      bash: %q (status %s)\n' "$bash_out" "$bash_status"
        printf '      mysh: %q (status %s)\n' "$OUT" "$STATUS"
    fi
done

echo "bash comparison: $pass/$total command lines match bash (stdout + exit status)"
[ "$pass" -eq "$total" ]
