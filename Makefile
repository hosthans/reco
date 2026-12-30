CC      ?= cc
MODE    ?= debug
BUILD   := build/$(MODE)

OS      := $(shell uname -s)

SODIUM_CFLAGS := $(shell pkg-config --cflags libsodium)
ifeq ($(OS),Darwin)
  SODIUM_LIBS := $(shell pkg-config --variable=libdir libsodium)/libsodium.a
else
  SODIUM_LIBS := $(shell pkg-config --libs libsodium)
endif

WARN     := -Wall -Wextra -Werror -Wshadow -Wconversion -Wvla -Wstrict-prototypes -Wmissing-prototypes
CFLAGS   := -std=c17 $(WARN) -Iinclude -Isrc -fPIC -fvisibility=hidden $(SODIUM_CFLAGS)
ifeq ($(OS),Darwin)
  APPFLAGS := -D_DARWIN_C_SOURCE
else
  APPFLAGS := -D_GNU_SOURCE
endif

ifeq ($(MODE),debug)
  OPT := -O1 -g3 -fno-omit-frame-pointer -fsanitize=address,undefined
else ifeq ($(MODE),release)
  OPT := -O2 -g -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3 -fstack-protector-strong
  ifneq ($(OS),Darwin)
    LDFLAGS += -Wl,-z,relro,-z,now
  endif
else
  $(error MODE must be debug or release)
endif

CORE_SRC := $(wildcard src/core/*.c src/core/*/*.c)
ifeq ($(OS),Darwin)
  PLATFORM_SRC := $(filter-out %_linux.c %_windows.c,$(wildcard src/platform/*.c))
else
  PLATFORM_SRC := $(filter-out %_macos.c %_windows.c,$(wildcard src/platform/*.c))
endif
APP_SRC  := $(PLATFORM_SRC) $(wildcard src/endpoint/*.c)
RELAY_SRC := $(wildcard src/relay/*.c)
PROGRAMS := $(BUILD)/reco $(BUILD)/reco-relay
ifeq ($(OS),Darwin)
  RELAY_SRC := $(filter-out %/main.c,$(RELAY_SRC))
  PROGRAMS := $(BUILD)/reco
endif
TEST_SRC := $(wildcard tests/unit/test_*.c)
FUZZ_SRC := $(wildcard fuzz/fuzz_*.c)
CORE_OBJ := $(CORE_SRC:%.c=$(BUILD)/%.o)
APP_OBJ  := $(APP_SRC:%.c=$(BUILD)/%.o)
RELAY_OBJ := $(RELAY_SRC:%.c=$(BUILD)/%.o)
PLATFORM_OBJ := $(PLATFORM_SRC:%.c=$(BUILD)/%.o)
APP_LIB  := $(filter-out %/main.o,$(APP_OBJ) $(RELAY_OBJ))
TESTS    := $(TEST_SRC:tests/unit/%.c=$(BUILD)/%)
FUZZERS  := $(FUZZ_SRC:fuzz/%.c=build/fuzz/%)

.PHONY: all gui test weaknesses lab-check rust check pkg release fuzz fuzz-check core-check format format-check hooks clean dist installer portable help
.DEFAULT_GOAL := all

all: $(PROGRAMS) $(BUILD)/libreco.a $(BUILD)/libreco.so compile_commands.json ## build app and library (default)

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(if $(filter-out src/core/%,$<),$(APPFLAGS)) $(OPT) -MMD -MP -c $< -o $@

$(BUILD)/libreco.a: $(CORE_OBJ)
	$(AR) $(if $(filter Darwin,$(OS)),rcs,rcsD) $@ $^

$(BUILD)/libreco.so: $(CORE_OBJ)
	$(CC) -shared $(OPT) $(LDFLAGS) $^ $(SODIUM_LIBS) -o $@

$(BUILD)/reco: $(APP_OBJ) $(BUILD)/libreco.a
	$(CC) $(OPT) $(LDFLAGS) $^ $(SODIUM_LIBS) -o $@

$(BUILD)/reco-relay: $(RELAY_OBJ) $(PLATFORM_OBJ) $(BUILD)/libreco.a
	$(CC) $(OPT) $(LDFLAGS) $^ $(SODIUM_LIBS) -o $@

$(BUILD)/test_%: $(BUILD)/tests/unit/test_%.o $(APP_LIB) $(BUILD)/libreco.a
	$(CC) $(OPT) $(LDFLAGS) $^ $(SODIUM_LIBS) -o $@

test: $(TESTS) ## run the C tests with AddressSanitizer and UBSan
	@failed=0; for t in $(TESTS); do UBSAN_OPTIONS=halt_on_error=1 ./$$t || failed=1; done; exit $$failed

$(BUILD)/weaknesses: tests/attack/weaknesses.c tests/unit/storm.h tests/unit/world.h $(APP_LIB) $(BUILD)/libreco.a
	$(CC) $(CFLAGS) $(APPFLAGS) -Itests/unit $(OPT) $(LDFLAGS) $(filter-out %.h,$^) $(SODIUM_LIBS) -o $@

weaknesses: all $(BUILD)/weaknesses ## show weaknesses and limits, fails while a fixable one remains
	@found=0; $(BUILD)/weaknesses 2>/dev/null || found=1; \
	if [ -x $(BUILD)/reco-relay ]; then tests/attack/invite_lost.sh $(BUILD) || found=1; fi; exit $$found

lab-check: all ## test the tunnel between three virtual computers
	tests/lab/lab.sh check

rust: ## build and test the Rust crates
	@command -v cargo >/dev/null || { echo "cargo is missing, see README.md"; exit 1; }
	cd rust && cargo test --workspace && cargo clippy --workspace --all-targets -- -D warnings

gui: all ## window for host and client
	cd rust && cargo run -p reco-gui

release: ## optimized build in build/release
	$(MAKE) MODE=release all

VERSION := $(shell awk '/define RECO_VERSION_(MAJOR|MINOR|PATCH)/{v=v s $$3; s="."} END{print v}' include/reco/reco.h)
DIST    := reco-$(VERSION)-linux-$(shell uname -m)

dist: ## release archive in build/, with window and install script
	$(MAKE) MODE=release build/release/reco build/release/reco-relay
	cd rust && cargo build --release -p reco-gui
	rm -rf build/$(DIST) && mkdir -p build/$(DIST)/bin
	install -m755 build/release/reco build/release/reco-relay rust/target/release/reco-gui rust/target/release/reco-setup build/$(DIST)/bin
	cp packaging/install.sh packaging/reco-relay.service packaging/reco.desktop packaging/reco-share packaging/reco-share.service packaging/icons/reco.png build/$(DIST)
	cp README.md CHANGELOG.md LICENSE build/$(DIST)
	cp packaging/notices/linux.txt build/$(DIST)/THIRD-PARTY.txt
	tar -C build --owner=0 --group=0 -czf build/$(DIST).tar.gz $(DIST)
	cd build && sha256sum $(DIST).tar.gz > $(DIST).tar.gz.sha256
	@echo "build/$(DIST).tar.gz"

portable: ## the installer built in Ubuntu 22.04, runs on other distributions too
	packaging/build-portable.sh

pkg: ## installer for macOS: build/reco-VERSION-macos-ARCH.dmg
	$(MAKE) MODE=release build/release/reco
	cd rust && cargo build --release -p reco-gui --bin reco-gui
	packaging/macos/build-pkg.sh $(VERSION)

installer: dist ## one file that installs reco: build/reco-VERSION-linux-ARCH.run
	cat packaging/run-header.sh build/$(DIST).tar.gz > build/$(DIST).run
	chmod +x build/$(DIST).run
	cd build && sha256sum $(DIST).run > $(DIST).run.sha256
	@echo "build/$(DIST).run"

FORBIDDEN := socket|bind|connect|listen|accept4?|send|sendto|sendmsg|recv|recvfrom|recvmsg|epoll_.*|poll|select|ioctl|open|open64|fopen|fopen64|time|clock_gettime|gettimeofday|sleep|usleep|nanosleep|printf|puts|exit|abort
core-check: $(CORE_OBJ) ## check that src/core uses no operating system functions
	@bad=$$(nm -u $(CORE_OBJ) | awk '{print $$NF}' | sed -e 's/@.*//' $(if $(filter Darwin,$(OS)),-e 's/^_//') | grep -xE '$(FORBIDDEN)' | sort -u); \
	if [ -n "$$bad" ]; then echo "src/core must not use:" $$bad; exit 1; fi; echo "core-check: ok"

check: all test core-check rust ## everything, run this before every commit

fuzz: $(FUZZERS) ## build all fuzzers (needs clang)
	@$(if $(FUZZERS),echo "Run for example: $(firstword $(FUZZERS)) -max_len=1500 -max_total_time=60",echo "No fuzzers yet, see fuzz/README.md")

# fuzzers that reach into the relay or the endpoint need their sources too
FUZZ_EXTRA_fuzz_relay    := src/relay/relay.c src/relay/pairing.c src/relay/cookie.c src/platform/log.c
FUZZ_EXTRA_fuzz_endpoint := src/endpoint/handler.c src/endpoint/pairing.c src/endpoint/access.c src/endpoint/filter.c src/platform/log.c
build/fuzz/fuzz_relay: $(FUZZ_EXTRA_fuzz_relay)
build/fuzz/fuzz_endpoint: $(FUZZ_EXTRA_fuzz_endpoint)
FUZZ_EXTRA_fuzz_filter   := src/endpoint/filter.c
build/fuzz/fuzz_filter: $(FUZZ_EXTRA_fuzz_filter)
FUZZ_EXTRA_fuzz_world := $(sort $(FUZZ_EXTRA_fuzz_relay) $(FUZZ_EXTRA_fuzz_endpoint))
build/fuzz/fuzz_world: $(FUZZ_EXTRA_fuzz_world) $(wildcard tests/unit/*.h)
FUZZ_EXTRA_fuzz_service_request := src/platform/service_request.c
build/fuzz/fuzz_service_request: $(FUZZ_EXTRA_fuzz_service_request)

build/fuzz/%: fuzz/%.c $(CORE_SRC) $(wildcard include/reco/*.h src/core/*.h src/core/*/*.h)
	@mkdir -p $(@D)
	clang -std=c17 $(APPFLAGS) -Iinclude -Isrc $(SODIUM_CFLAGS) -O1 -g -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined $< $(FUZZ_EXTRA_$*) $(CORE_SRC) $(SODIUM_LIBS) -o $@

FUZZ_SECONDS ?= 60
fuzz-check: $(FUZZERS) ## run every fuzzer for FUZZ_SECONDS
	@for f in $(FUZZERS); do echo "$$f"; mkdir -p "$$f.corpus"; \
	$$f -max_len=1500 -max_total_time=$(FUZZ_SECONDS) -close_fd_mask=3 -artifact_prefix="$$f-" "$$f.corpus" || exit 1; done

C_FILES = $(wildcard include/reco/*.h src/*/*.[ch] src/core/*/*.[ch] tests/unit/*.[ch] tests/attack/*.c fuzz/*.c)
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
