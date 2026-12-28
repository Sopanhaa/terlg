VERSION := $(shell tr -d ' \t\r\n' < VERSION)

CC ?= cc
PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
DESTDIR ?=

REPRODUCIBLE ?= 0
STRIP_BINARY ?= 0

# CFLAGS, CPPFLAGS, LDFLAGS and LDLIBS can be overridden; these are required.
CFLAGS ?= -O2 -g
ALL_CPPFLAGS = -Isrc -D_GNU_SOURCE -DTERLG_VERSION=\"$(VERSION)\" $(CPPFLAGS)
ALL_CFLAGS = -std=c17 -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes \
	-Wmissing-prototypes -Wformat=2 -Wvla -pthread -MMD -MP $(CFLAGS)
ALL_LDFLAGS = -pthread $(LDFLAGS)
ALL_LDLIBS = -lm $(LDLIBS)

ifeq ($(REPRODUCIBLE),1)
ALL_CFLAGS += -ffile-prefix-map=$(CURDIR)=.
endif

SOURCES := $(wildcard src/*.c src/*/*.c)
OBJECTS := $(patsubst src/%.c,build/obj/%.o,$(SOURCES))
LIB_OBJECTS := $(filter-out build/obj/main.o,$(OBJECTS))
TEST_SOURCES := $(wildcard tests/test_*.c)
TEST_OBJECTS := $(patsubst tests/%.c,build/tests/%.o,$(TEST_SOURCES))
TEST_BINS := $(patsubst tests/%.c,build/tests/%,$(TEST_SOURCES))

UNAME_M := $(shell uname -m)
ARCH := $(if $(filter amd64 x86_64,$(UNAME_M)),x86_64,$(if $(filter arm64 aarch64,$(UNAME_M)),aarch64,$(UNAME_M)))
DIST_ARCHIVE := dist/terlg-linux-$(ARCH).tar.gz

.PHONY: all test install uninstall dist clean version

all: build/terlg build/terminal-lyrics

version:
	@printf '%s\n' '$(VERSION)'

build/terlg: $(OBJECTS)
	@mkdir -p $(@D)
	$(CC) $(ALL_CFLAGS) $(OBJECTS) $(ALL_LDFLAGS) $(ALL_LDLIBS) -o $@
ifeq ($(STRIP_BINARY),1)
	strip $@
endif

build/terminal-lyrics: build/terlg
	@ln -sf terlg $@

build/obj/%.o: src/%.c VERSION
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) -c $< -o $@

build/tests/%.o: tests/%.c VERSION
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) -c $< -o $@

build/tests/%: build/tests/%.o $(LIB_OBJECTS)
	$(CC) $(ALL_CFLAGS) $^ $(ALL_LDFLAGS) $(ALL_LDLIBS) -o $@

test: all $(TEST_BINS)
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
-include $(OBJECTS:.o=.d) $(TEST_OBJECTS:.o=.d)
