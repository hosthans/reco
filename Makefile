CC      ?= cc
MODE    ?= debug
BUILD   := build/$(MODE)

SODIUM_CFLAGS := $(shell pkg-config --cflags libsodium)
SODIUM_LIBS   := $(shell pkg-config --libs libsodium)

WARN     := -Wall -Wextra -Werror -Wshadow -Wconversion -Wvla -Wstrict-prototypes -Wmissing-prototypes
CFLAGS   := -std=c17 $(WARN) -Iinclude -Isrc -fPIC -fvisibility=hidden $(SODIUM_CFLAGS)
APPFLAGS := -D_GNU_SOURCE

ifeq ($(MODE),debug)
  OPT := -O1 -g3 -fno-omit-frame-pointer -fsanitize=address,undefined
else ifeq ($(MODE),release)
  OPT := -O2 -g -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3 -fstack-protector-strong
  LDFLAGS += -Wl,-z,relro,-z,now
else
  $(error MODE must be debug or release)
endif

CORE_SRC := $(wildcard src/core/*.c src/core/*/*.c)
PLATFORM_SRC := $(wildcard src/platform/*.c)
APP_SRC  := $(PLATFORM_SRC) $(wildcard src/endpoint/*.c)
RELAY_SRC := $(wildcard src/relay/*.c)
TEST_SRC := $(wildcard tests/unit/test_*.c)
FUZZ_SRC := $(wildcard fuzz/fuzz_*.c)
CORE_OBJ := $(CORE_SRC:%.c=$(BUILD)/%.o)
APP_OBJ  := $(APP_SRC:%.c=$(BUILD)/%.o)
RELAY_OBJ := $(RELAY_SRC:%.c=$(BUILD)/%.o)
PLATFORM_OBJ := $(PLATFORM_SRC:%.c=$(BUILD)/%.o)
APP_LIB  := $(filter-out %/main.o,$(APP_OBJ) $(RELAY_OBJ))
TESTS    := $(TEST_SRC:tests/unit/%.c=$(BUILD)/%)
FUZZERS  := $(FUZZ_SRC:fuzz/%.c=build/fuzz/%)

.PHONY: all test lab-check rust check release fuzz core-check format format-check hooks clean help
.DEFAULT_GOAL := all

all: $(BUILD)/reco $(BUILD)/reco-relay $(BUILD)/libreco.a $(BUILD)/libreco.so compile_commands.json ## build app and library (default)

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(if $(filter-out src/core/%,$<),$(APPFLAGS)) $(OPT) -MMD -MP -c $< -o $@

$(BUILD)/libreco.a: $(CORE_OBJ)
	$(AR) rcsD $@ $^

$(BUILD)/libreco.so: $(CORE_OBJ)
	$(CC) -shared $(OPT) $(LDFLAGS) $^ $(SODIUM_LIBS) -o $@

$(BUILD)/reco: $(APP_OBJ) $(BUILD)/libreco.a
	$(CC) $(OPT) $(LDFLAGS) $^ $(SODIUM_LIBS) -o $@

$(BUILD)/reco-relay: $(RELAY_OBJ) $(PLATFORM_OBJ) $(BUILD)/libreco.a
	$(CC) $(OPT) $(LDFLAGS) $^ $(SODIUM_LIBS) -o $@

$(BUILD)/test_%: $(BUILD)/tests/unit/test_%.o $(APP_LIB) $(BUILD)/libreco.a
	$(CC) $(OPT) $(LDFLAGS) $^ $(SODIUM_LIBS) -o $@

test: $(TESTS) ## run the C tests with AddressSanitizer and UBSan
	@failed=0; for t in $(TESTS); do ./$$t || failed=1; done; exit $$failed

lab-check: all ## test the tunnel between two virtual computers (asks for sudo)
	sudo tests/lab/lab.sh check

rust: ## build and test the Rust crates
	@command -v cargo >/dev/null || { echo "cargo is missing, see README.md"; exit 1; }
	cd rust && cargo test --workspace && cargo clippy --workspace --all-targets -- -D warnings

release: ## optimized build in build/release
	$(MAKE) MODE=release all

FORBIDDEN := socket|bind|connect|listen|accept4?|send|sendto|sendmsg|recv|recvfrom|recvmsg|epoll_.*|poll|select|ioctl|open|open64|fopen|fopen64|time|clock_gettime|gettimeofday|sleep|usleep|nanosleep|printf|puts|exit|abort
core-check: $(CORE_OBJ) ## check that src/core uses no operating system functions
	@bad=$$(nm -u $(CORE_OBJ) | awk '{print $$NF}' | sed 's/@.*//' | grep -xE '$(FORBIDDEN)' | sort -u); \
	if [ -n "$$bad" ]; then echo "src/core must not use:" $$bad; exit 1; fi; echo "core-check: ok"

check: all test core-check rust ## everything, run this before every commit

fuzz: $(FUZZERS) ## build all fuzzers (needs clang)
	@$(if $(FUZZERS),echo "Run for example: $(firstword $(FUZZERS)) -max_len=1500 -max_total_time=60",echo "No fuzzers yet, see fuzz/README.md")

build/fuzz/%: fuzz/%.c $(CORE_SRC) $(wildcard include/reco/*.h src/core/*.h src/core/*/*.h)
	@mkdir -p $(@D)
	clang -std=c17 -Iinclude -Isrc $(SODIUM_CFLAGS) -O1 -g -fsanitize=fuzzer,address,undefined $< $(CORE_SRC) $(SODIUM_LIBS) -o $@

C_FILES = $(wildcard include/reco/*.h src/*/*.[ch] src/core/*/*.[ch] tests/unit/*.[ch] fuzz/*.c)
format: ## format all C and Rust code
	clang-format -i $(C_FILES)
	cd rust && cargo fmt

format-check: ## check the formatting without changing files
	clang-format --dry-run -Werror $(C_FILES)
	@if command -v cargo >/dev/null; then cd rust && cargo fmt --check; fi

hooks: ## check automatically before each git commit
	git config core.hooksPath .githooks

compile_commands.json: Makefile $(CORE_SRC) $(APP_SRC) $(RELAY_SRC) $(TEST_SRC)
	@{ echo '['; sep=''; for f in $(CORE_SRC) $(APP_SRC) $(RELAY_SRC) $(TEST_SRC); do \
	  case $$f in src/core/*) extra='';; *) extra='$(APPFLAGS)';; esac; \
	  printf '%s{"directory":"%s","file":"%s","command":"$(CC) $(CFLAGS) %s -c %s"}\n' "$$sep" "$(CURDIR)" "$$f" "$$extra" "$$f"; \
	  sep=','; done; echo ']'; } > $@

clean: ## remove all build results
	rm -rf build rust/target compile_commands.json

help: ## show this list
	@grep -hE '^[a-z-]+:.*## ' Makefile | awk -F':.*## ' '{printf "  make %-12s %s\n", $$1, $$2}'

.SECONDARY:

-include $(CORE_OBJ:.o=.d) $(APP_OBJ:.o=.d) $(RELAY_OBJ:.o=.d) $(TEST_SRC:%.c=$(BUILD)/%.d)
