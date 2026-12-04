# mysh Makefile
#
#   make          build ./mysh
#   make test     unit tests (tests/test_*.c), end-to-end tests (tests/run_tests.sh),
#                 interactive tests on a pseudo-terminal (tests/run_pty_tests.py)
#                 and the bash comparison (tests/compare_with_bash.sh)
#   make asan     rebuild everything with AddressSanitizer + UBSan and run the tests
#   make valgrind run the tests with every mysh process under Valgrind (Linux only)
#   make compare  run tests/compare_with_bash.sh and print the score
#   make lint     static analysis with cppcheck (skipped if it isn't installed)
#   make clean    remove build output
#
# BUILD, BIN and SAN are overridable so `asan` can reuse the same rules with
# a separate object directory (sanitized and plain objects must not mix).

BUILD ?= build
# Seconds the tests give a background job to finish; slow builds raise it.
BG_SETTLE ?= 0.5
BIN   ?= mysh
SAN   ?=

CC       ?= cc
CPPFLAGS := -D_POSIX_C_SOURCE=200809L
CFLAGS   := -std=c11 -Wall -Wextra -Werror -pedantic -g $(SAN)
LDFLAGS  := $(SAN)

SANITIZERS := -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all

SRCS      := $(wildcard src/*.c)
OBJS      := $(SRCS:src/%.c=$(BUILD)/%.o)
LIB_OBJS  := $(filter-out $(BUILD)/main.o,$(OBJS))
UNIT_SRCS := $(wildcard tests/test_*.c)
UNIT_BINS := $(UNIT_SRCS:tests/%.c=$(BUILD)/%)
# Always built without sanitizers: on macOS the ASan runtime keeps an extra
# fd open in every instrumented process, which would look like a leak.
FDCHECK   := build/tools/fdcheck
# Runs the e2e tests with SIGPIPE at its default (CI runners ignore it).
SIGDFL    := build/tools/sigdfl

.PHONY: all test unit e2e compare asan valgrind lint clean

all: $(BIN)

$(BIN): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

# Unit tests link against every module except main.o.
$(BUILD)/test_%: tests/test_%.c tests/test.h $(LIB_OBJS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc -o $@ $< $(LIB_OBJS) $(LDFLAGS)

# Test helpers (fdcheck: print the open fds of whatever process runs it;
# sigdfl: run a command with SIGPIPE reset to the default).
build/tools/%: tests/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -std=c11 -Wall -Wextra -Werror -pedantic -o $@ $<

test: unit e2e compare

unit: $(UNIT_BINS)
	@for t in $(UNIT_BINS); do ./$$t || exit 1; done

# The pty tests need python3 (for its pty module); skip them without it.
PTY_TESTS := if command -v python3 >/dev/null 2>&1; then tests/run_pty_tests.py; \
             else echo "pty tests skipped: python3 not found"; fi

e2e: $(BIN) $(FDCHECK) $(SIGDFL)
	@MYSH=./$(BIN) FDCHECK="$(CURDIR)/$(FDCHECK)" BG_SETTLE=$(BG_SETTLE) $(SIGDFL) tests/run_tests.sh
	@export MYSH=./$(BIN); $(PTY_TESTS)

compare: $(BIN) $(SIGDFL)
	@MYSH=./$(BIN) BG_SETTLE=$(BG_SETTLE) $(SIGDFL) tests/compare_with_bash.sh

asan:
	$(MAKE) test BUILD=build/asan BIN=mysh-asan SAN="$(SANITIZERS)" BG_SETTLE=1.5

VALGRIND := valgrind --quiet --leak-check=full --errors-for-leak-kinds=definite,indirect \
            --error-exitcode=99 --child-silent-after-fork=yes

valgrind: $(BIN) $(UNIT_BINS) $(FDCHECK) $(SIGDFL)
	@for t in $(UNIT_BINS); do $(VALGRIND) ./$$t || exit 1; done
	@MYSH=./$(BIN) FDCHECK="$(CURDIR)/$(FDCHECK)" MYSH_WRAP="$(VALGRIND)" TEST_TIMEOUT=60 \
		BG_SETTLE=2 $(SIGDFL) tests/run_tests.sh
	@export MYSH=./$(BIN) MYSH_WRAP="$(VALGRIND)" TEST_TIMEOUT=60; $(PTY_TESTS)

CPPCHECK_FLAGS := --std=c11 --enable=warning,style,performance,portability \
                  --inline-suppr --quiet --error-exitcode=1 \
                  --suppress=missingIncludeSystem $(CPPFLAGS) -Isrc

lint:
	@if command -v cppcheck >/dev/null 2>&1; then \
		cppcheck $(CPPCHECK_FLAGS) src tests/*.c && echo "lint: cppcheck found nothing"; \
	else \
		echo "lint skipped: cppcheck not found"; \
	fi

clean:
	rm -rf build mysh mysh-asan

-include $(OBJS:.o=.d)
