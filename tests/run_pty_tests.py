#!/usr/bin/env python3
"""
Interactive tests for mysh: run it on a pseudo-terminal and press keys.

Ctrl-C and Ctrl-\\ only mean something on a terminal: the tty driver turns
those keys into SIGINT / SIGQUIT for every process in the foreground process
group. So these tests give mysh a real (pseudo-)terminal with pty.fork(),
which makes isatty(0) true and puts mysh and its children in the terminal's
foreground group, then type the actual control characters.

Environment (same as tests/run_tests.sh):
  MYSH          binary under test (default ./mysh)
  MYSH_WRAP     command prefix, e.g. "valgrind --error-exitcode=99"
  TEST_TIMEOUT  seconds to wait for expected output (default 10)

Usage: tests/run_pty_tests.py [NAME_FILTER]
"""
import os
import pty
import resource
import select
import shlex
import shutil
import signal
import sys
import tempfile
import time

PROMPT = b"mysh$ "
TIMEOUT = float(os.environ.get("TEST_TIMEOUT", "10"))
# Time for a command to start before a key is pressed. Generous, because
# under Valgrind starting a process is slow.
SETTLE = 1.0 if os.environ.get("MYSH_WRAP") else 0.3

CTRL_C = b"\x03"
CTRL_BACKSLASH = b"\x1c"
CTRL_D = b"\x04"


class Failure(Exception):
    pass


class Session:
    """One mysh process on a fresh pty, in a fresh working directory."""

    def __init__(self, workdir):
        mysh = os.path.abspath(os.environ.get("MYSH", "./mysh"))
        argv = shlex.split(os.environ.get("MYSH_WRAP", "")) + [mysh]
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            self._exec_child(argv, workdir)
        self.output = b""
        self.pos = 0  # expect() searches output after this point
        self.status = None

    @staticmethod
    def _exec_child(argv, workdir):
        try:
            # Python ignores SIGPIPE; ignored signals survive exec, so undo it.
            signal.signal(signal.SIGPIPE, signal.SIG_DFL)
            # Ctrl-\ makes the killed command dump core; don't litter files.
            resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
            os.chdir(workdir)
            os.execvp(argv[0], argv)
        finally:
            os._exit(127)

    def _read_some(self, deadline):
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            return False
        ready, _, _ = select.select([self.fd], [], [], remaining)
        if not ready:
            return False
        try:
            data = os.read(self.fd, 4096)
        except OSError:  # EIO on Linux once the child has exited
            data = b""
        if not data:
            raise Failure("mysh exited while waiting for output")
        self.output += data
        return True

    def expect(self, pattern, timeout=TIMEOUT):
        """Wait until pattern appears in new output; consume up to it."""
        deadline = time.monotonic() + timeout
        while True:
            i = self.output.find(pattern, self.pos)
            if i >= 0:
                self.pos = i + len(pattern)
                return
            if not self._read_some(deadline):
                raise Failure("timed out waiting for %r" % pattern)

    def saw(self, text, why):
        """Fail unless text appeared anywhere in the output so far."""
        if text not in self.output:
            raise Failure(why)

    def send(self, data):
        os.write(self.fd, data)

    def run(self, line):
        """Type a command line and wait for the next prompt."""
        self.send(line.encode() + b"\n")
        self.expect(PROMPT)

    def wait_exit(self, timeout=TIMEOUT):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            pid, wstatus = os.waitpid(self.pid, os.WNOHANG)
            if pid:
                self.status = os.waitstatus_to_exitcode(wstatus)
                return self.status
            try:  # keep draining so the child never blocks writing
                self._read_some(min(deadline, time.monotonic() + 0.05))
            except Failure:
                pass
        raise Failure("mysh did not exit")

    def kill(self):
        if self.status is None:
            try:
                os.kill(self.pid, signal.SIGKILL)
                os.waitpid(self.pid, 0)
            except OSError:
                pass
        os.close(self.fd)


# --------------------------------------------------------------- the tests
# Each test gets a session already showing its first prompt, and must leave
# mysh running; the runner then types `exit` and checks it exits cleanly.
# Output checks use markers like RE""ACHED: the terminal echoes what we type
# (RE""ACHED), but only a command that really ran prints REACHED.


def test_prompt_and_a_command(s):
    s.run('echo he""llo')
    s.saw(b"hello", "command output missing")


def test_ctrl_c_at_empty_prompt(s):
    s.send(CTRL_C)
    s.expect(PROMPT)
    s.run("echo alive $?")
    s.saw(b"alive 130", "expected $? = 130 after ^C, as in bash")


def test_ctrl_c_discards_half_typed_line(s):
    s.send(b'echo PART""IAL')
    s.send(CTRL_C)
    s.expect(PROMPT)
    s.run("echo next")
    if b"PARTIAL" in s.output:
        raise Failure("the interrupted line was run")


def test_ctrl_c_kills_only_the_foreground_command(s):
    s.send(b'sleep 10; echo RE""ACHED\n')
    time.sleep(SETTLE)
    start = time.monotonic()
    s.send(CTRL_C)
    s.expect(PROMPT)
    if time.monotonic() - start > 5:
        raise Failure("prompt came back only after sleep finished")
    s.run("echo status $?")
    s.saw(b"status 130", "expected status 130 from the killed sleep")
    if b"REACHED" in s.output:
        raise Failure("rest of the line ran after Ctrl-C")


def test_ctrl_c_kills_every_stage_of_a_pipeline(s):
    s.send(b"sleep 10 | sleep 10\n")
    time.sleep(SETTLE)
    s.send(CTRL_C)
    s.expect(PROMPT, timeout=5)
    s.run("echo status $?")
    s.saw(b"status 130", "expected status 130")


def test_ctrl_backslash_at_prompt_is_ignored(s):
    s.send(CTRL_BACKSLASH)
    s.run('echo ali""ve')
    s.saw(b"alive", "shell did not run the next command")


def test_ctrl_backslash_kills_the_command(s):
    s.send(b"sleep 10\n")
    time.sleep(SETTLE)
    s.send(CTRL_BACKSLASH)
    s.expect(PROMPT, timeout=5)
    s.run("echo status $?")
    s.saw(b"status 131", "expected status 131 (128 + SIGQUIT)")


def test_children_do_not_inherit_ignored_sigquit(s):
    # The shell ignores SIGQUIT; if the child kept that, sh would survive.
    s.run("sh -c 'kill -QUIT $$'; echo status $?")
    s.saw(b"status 131", "child still ignores SIGQUIT")


def test_sigint_to_the_child_alone_does_not_stop_the_line(s):
    # Only sh gets SIGINT (not the terminal's process group), so the shell
    # was not interrupted and runs the rest of the line.
    s.run("sh -c 'kill -INT $$'; echo after $?")
    s.saw(b"after 130", "expected 'after 130'")


def test_shell_survives_many_ctrl_c(s):
    for _ in range(5):
        s.send(CTRL_C)
        s.expect(PROMPT)
    s.run("echo st\"\"ill here")
    s.saw(b"still here", "shell stopped responding")


TESTS = [obj for name, obj in sorted(globals().items()) if name.startswith("test_")]


def run_one(test, scratch):
    workdir = tempfile.mkdtemp(dir=scratch)
    s = Session(workdir)
    try:
        s.expect(PROMPT)
        test(s)
        # `exit 0` must give 0: anything else is a sanitizer/Valgrind error
        # code or a crash.
        s.send(b"exit 0\n")
        status = s.wait_exit()
        if status != 0:
            return "mysh exited with %r after `exit 0`\n  output: %r" % (
                status, s.output[-400:])
        return None
    except Failure as e:
        return "%s\n  output so far: %r" % (e, s.output[-400:])
    finally:
        s.kill()


def run_exit_check(scratch):
    """Ctrl-D exits with $?, and a clean `exit 0` gives 0 (no leaks/errors)."""
    workdir = tempfile.mkdtemp(dir=scratch)
    s = Session(workdir)
    try:
        s.expect(PROMPT)
        s.run("false")
        s.send(CTRL_D)
        if s.wait_exit() != 1:
            return "Ctrl-D after false should exit 1, got %r" % s.status
        return None
    except Failure as e:
        return "%s\n  output so far: %r" % (e, s.output[-400:])
    finally:
        s.kill()


def main():
    name_filter = sys.argv[1] if len(sys.argv) > 1 else ""
    scratch = tempfile.mkdtemp(prefix="mysh-pty-")
    os.environ["HOME"] = scratch
    os.environ["LC_ALL"] = "C"
    passed = failed = 0
    try:
        cases = [(t.__name__, lambda t=t: run_one(t, scratch)) for t in TESTS]
        cases.append(("test_ctrl_d_exits_with_last_status", lambda: run_exit_check(scratch)))
        for name, case in cases:
            if name_filter not in name:
                continue
            error = case()
            if error is None:
                passed += 1
            else:
                failed += 1
                print("FAIL: pty: %s: %s" % (name, error))
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    print("pty: %d passed, %d failed" % (passed, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
