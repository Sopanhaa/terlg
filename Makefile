VERSION := $(shell tr -d ' \t\r\n' < VERSION)

CXX ?= c++
PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
DESTDIR ?=

STATIC_LIBSTDCXX ?= 0
REPRODUCIBLE ?= 0
STRIP_BINARY ?= 0

CPPFLAGS += -Iinclude -D_GNU_SOURCE -DTERLG_VERSION=\"$(VERSION)\"
CXXFLAGS ?= -O2 -g
CXXFLAGS += -std=c++17 -Wall -Wextra -Wpedantic -pthread -MMD -MP
LDFLAGS += -pthread

ifeq ($(REPRODUCIBLE),1)
CXXFLAGS += -ffile-prefix-map=$(CURDIR)=.
endif

ifeq ($(STATIC_LIBSTDCXX),1)
LDFLAGS += -static-libstdc++ -static-libgcc
endif

SOURCES := $(wildcard src/*.cpp)
OBJECTS := $(patsubst src/%.cpp,build/%.o,$(SOURCES))
LIB_OBJECTS := $(filter-out build/main.o,$(OBJECTS))
TEST_SOURCES := $(wildcard tests/test_*.cpp)
TEST_OBJECTS := $(patsubst tests/%.cpp,build/tests/%.o,$(TEST_SOURCES))
TEST_BINS := $(patsubst tests/%.cpp,build/tests/%,$(TEST_SOURCES))

# C17 implementation, built beside the C++ one until the migration is complete.
CC ?= cc
CFLAGS ?= -O2 -g
C_FLAGS = -std=c17 $(CFLAGS) -Isrc -D_GNU_SOURCE -DTERLG_VERSION=\"$(VERSION)\" -pthread -MMD -MP \
	-Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wformat=2 -Wvla
C_OBJECTS := $(patsubst src/%.c,build/c/%.o,src/app.c $(wildcard src/*/*.c))
C_TEST_BINS := $(patsubst tests/%.c,build/c/tests/%,$(wildcard tests/test_*.c))

UNAME_M := $(shell uname -m)
ARCH := $(if $(filter amd64 x86_64,$(UNAME_M)),x86_64,$(if $(filter arm64 aarch64,$(UNAME_M)),aarch64,$(UNAME_M)))
DIST_ARCHIVE := dist/terlg-linux-$(ARCH).tar.gz

.PHONY: all test install uninstall dist clean version

all: build/terlg build/terminal-lyrics

version:
	@printf '%s\n' '$(VERSION)'

build/terlg: $(OBJECTS)
	@mkdir -p $(@D)
	$(CXX) $(OBJECTS) $(LDFLAGS) $(LDLIBS) -o $@
ifeq ($(STRIP_BINARY),1)
	strip $@
endif

build/terminal-lyrics: build/terlg
	@ln -sf terlg $@

build/%.o: src/%.cpp VERSION
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

build/tests/%.o: tests/%.cpp VERSION
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

build/tests/%: build/tests/%.o $(LIB_OBJECTS)
	@mkdir -p $(@D)
	$(CXX) $^ $(LDFLAGS) $(LDLIBS) -o $@

build/c/tests/%.o: tests/%.c VERSION
	@mkdir -p $(@D)
	$(CC) $(C_FLAGS) -c $< -o $@

build/c/%.o: src/%.c VERSION
	@mkdir -p $(@D)
	$(CC) $(C_FLAGS) -c $< -o $@

build/c/tests/%: build/c/tests/%.o $(C_OBJECTS)
	$(CC) $^ $(LDFLAGS) -lm $(LDLIBS) -o $@

build/terlg-c: build/c/main.o $(C_OBJECTS)
	$(CC) $^ $(LDFLAGS) -lm $(LDLIBS) -o $@

test: all build/terlg-c $(TEST_BINS) $(C_TEST_BINS)
	@sh tests/test_cli.sh "$(CURDIR)/build/terlg-c"
	@set -e; for test in $(C_TEST_BINS); do "$$test" $$(case $$test in *_terminal) echo build/terlg-c;; esac); done
	@set -e; for test in $(TEST_BINS); do \
		if [ "$$test" = "build/tests/test_terminal" ]; then \
			"$$test" "$(CURDIR)/build/terlg"; \
		else \
			"$$test"; \
		fi; \
	done
	@sh tests/test_cli.sh "$(CURDIR)/build/terlg"

install: all
	install -d "$(DESTDIR)$(BINDIR)"
	install -m 0755 build/terlg "$(DESTDIR)$(BINDIR)/terlg"
	@if [ -f shell/completions/terlg.bash ]; then \
		install -d "$(DESTDIR)$(DATADIR)/bash-completion/completions"; \
		install -m 0644 shell/completions/terlg.bash "$(DESTDIR)$(DATADIR)/bash-completion/completions/terlg"; \
	fi
	@if [ -f shell/completions/terlg.fish ]; then \
		install -d "$(DESTDIR)$(DATADIR)/fish/vendor_completions.d"; \
		install -m 0644 shell/completions/terlg.fish "$(DESTDIR)$(DATADIR)/fish/vendor_completions.d/terlg.fish"; \
	fi

uninstall:
	$(RM) "$(DESTDIR)$(BINDIR)/terlg"
	$(RM) "$(DESTDIR)$(DATADIR)/bash-completion/completions/terlg"
	$(RM) "$(DESTDIR)$(DATADIR)/fish/vendor_completions.d/terlg.fish"

dist: all
	@set -eu; \
	stage="dist/stage-terlg-linux-$(ARCH)"; \
	rm -rf "$$stage" "$(DIST_ARCHIVE)"; \
	mkdir -p "$$stage/completions"; \
	install -m 0755 build/terlg "$$stage/terlg"; \
	install -m 0644 LICENSE "$$stage/LICENSE"; \
	install -m 0644 README.md "$$stage/README.md"; \
	install -m 0644 VERSION "$$stage/VERSION"; \
	if [ -f shell/completions/terlg.bash ]; then install -m 0644 shell/completions/terlg.bash "$$stage/completions/terlg.bash"; fi; \
	if [ -f shell/completions/terlg.fish ]; then install -m 0644 shell/completions/terlg.fish "$$stage/completions/terlg.fish"; fi; \
	tar_args="--sort=name --owner=0 --group=0 --numeric-owner"; \
	if [ -n "$${SOURCE_DATE_EPOCH:-}" ]; then tar_args="$$tar_args --mtime=@$${SOURCE_DATE_EPOCH}"; fi; \
	tar $$tar_args -C "$$stage" -czf "$(DIST_ARCHIVE)" .; \
	rm -rf "$$stage"; \
	(cd dist && sha256sum "terlg-linux-$(ARCH).tar.gz" > SHA256SUMS); \
	printf 'Created %s and dist/SHA256SUMS\n' "$(DIST_ARCHIVE)"

clean:
	$(RM) -r build dist

.SECONDARY: $(TEST_OBJECTS)
-include $(C_OBJECTS:.o=.d) $(OBJECTS:.o=.d) $(TEST_OBJECTS:.o=.d)
