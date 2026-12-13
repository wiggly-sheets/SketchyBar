SHELL := /bin/bash
VERSION ?=
REMOTE ?= origin
INSTALL_DIR ?= $(HOME)/.local/bin

CFLAGS   = -std=c99 -Wall -O3 -ffast-math -fvisibility=hidden -fno-common

CODESIGN_IDENTITY ?= -
CODESIGN_ENTITLEMENTS ?= sketchybar.entitlements

ODIR     = bin
SRC      = src
RELDIR   = release

include common.mk

# Any header edit must rebuild every object, or incremental arch builds link
# stale ones. Mirrors tests/Makefile.
HEADERS = $(wildcard $(SRC)/*.h) $(wildcard $(SRC)/*/*.h)

OBJ  = $(patsubst %, $(ODIR)/%, $(_OBJ))

# A release passes VERSION=2.25.0. These defines win over the defaults in
# src/sketchybar.c, so the version the binary prints and the tag always agree.
# A prerelease suffix is not part of the numbers.
version_core  = $(firstword $(subst -, ,$(VERSION)))
version_major = $(word 1,$(subst ., ,$(version_core)))
version_minor = $(word 2,$(subst ., ,$(version_core)))
version_patch = $(word 3,$(subst ., ,$(version_core)))
VERSION_DEFS  = $(if $(VERSION),-DMAJOR=$(version_major) -DMINOR=$(version_minor) -DPATCH=$(version_patch))
VERSION_PATTERN = ^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(-.*)?$$
# Validate whenever VERSION is set, not only in release targets, so a plain
# build fails here instead of inside the compiler on -DMINOR=08 style input.
ifneq ($(VERSION),)
ifneq ($(shell printf %s '$(VERSION)' | grep -Eq '$(VERSION_PATTERN)' && echo ok),ok)
$(error malformed VERSION '$(VERSION)', expected e.g. VERSION=1.2.3)
endif
endif

.DEFAULT_GOAL := help

.PHONY: help all build clean arm arm64 x86 universal debug asan leak profile \
				test test-asan verify install run release-artifacts release-notes release \
				_require_version

help:
	@printf '%s\n' \
		'SketchyBar' \
		'' \
		'  make build                       build the universal binary into bin/' \
		'  make install                     install the binary into $(INSTALL_DIR)' \
		'  make run                         build, then start the bar from bin/' \
		'  make test                        check the changelog and run the tests' \
		'  make test-asan                   run the tests under ASan and UBSan' \
		'  make arm64                       build for Apple silicon' \
		'  make x86                         build for Intel' \
		'  make universal                   build both and combine them with lipo' \
		'  make debug                       build unoptimized with symbols (arm64)' \
		'  make asan                        build with ASan and UBSan, then run' \
		'  make leak                        build and run the leak checker' \
		'' \
		'  make release-artifacts VERSION=2.25.0   build the release assets into release/' \
		'  make verify VERSION=2.25.0              check the checksums and the reported version' \
		'  make release-notes VERSION=2.25.0       print the changelog section' \
		'  make release VERSION=2.25.0             changelog bump, test, build, commit, tag' \
		'' \
		'  make clean                       remove bin/'

_require_version:
	@if [ -z "$(VERSION)" ]; then \
		echo "error: $(MAKECMDGOALS) needs a version, for example: make $(MAKECMDGOALS) VERSION=1.2.3" >&2; \
		exit 1; \
	fi
	@if ! [[ "$(VERSION)" =~ $(VERSION_PATTERN) ]]; then \
		echo "error: malformed VERSION '$(VERSION)', expected e.g. VERSION=1.2.3" >&2; \
		exit 1; \
	fi

all:
	$(MAKE) clean
	$(MAKE) universal

build:
	$(MAKE) clean
	$(MAKE) universal

leak: CFLAGS=-std=c99 -Wall -g
leak: clean arm64
leak:
	# The debug entitlements already carry get-task-allow, so no re-sign step.
	leaks -atExit -- ./bin/sketchybar

x86: CFLAGS+=-target x86_64-apple-macos10.13
x86: $(ODIR)/sketchybar

arm64: CFLAGS+=-target arm64-apple-macos11
arm64: $(ODIR)/sketchybar

universal:
	$(MAKE) x86
	mv $(ODIR)/sketchybar $(ODIR)/sketchybar_x86
	rm -rf $(ODIR)/*.o*
	$(MAKE) arm64
	mv $(ODIR)/sketchybar $(ODIR)/sketchybar_arm64
	lipo -create -output $(ODIR)/sketchybar $(ODIR)/sketchybar_x86 $(ODIR)/sketchybar_arm64

debug: CFLAGS=-std=c99 -Wall -g
debug: arm64

asan: CFLAGS=-std=c99 -Wall -g -fsanitize=address -fsanitize=undefined -fno-omit-frame-pointer
asan: clean arm64
	./bin/sketchybar

test:
	./scripts/changelog.sh check
	$(MAKE) -C tests test

test-asan:
	$(MAKE) -C tests test-asan

release-artifacts: _require_version
	rm -rf $(RELDIR)
	mkdir $(RELDIR)
	$(MAKE) clean
	$(MAKE) x86 VERSION=$(VERSION) CODESIGN_ENTITLEMENTS=
	gzip -n -c $(ODIR)/sketchybar > $(RELDIR)/sketchybar-$(version_core)-x86_64-macos.gz
	$(MAKE) clean
	$(MAKE) arm64 VERSION=$(VERSION) CODESIGN_ENTITLEMENTS=
	gzip -n -c $(ODIR)/sketchybar > $(RELDIR)/sketchybar-$(version_core)-arm64-macos.gz
	cd $(RELDIR) && shasum -a 256 sketchybar-*macos.gz > checksums.txt
	cd $(RELDIR) && shasum -a 256 -c checksums.txt
	@cat $(RELDIR)/checksums.txt

verify: _require_version release-artifacts
	@set -e; \
	case "$$(uname -m)" in \
		arm64) suffix=arm64-macos ;; \
		*) suffix=x86_64-macos ;; \
	esac; \
	tmp=$$(mktemp -d); \
	gunzip -c "$(RELDIR)/sketchybar-$(version_core)-$$suffix.gz" > "$$tmp/sketchybar"; \
	chmod 0555 "$$tmp/sketchybar"; \
	reported="$$("$$tmp/sketchybar" --version)"; \
	rm -rf "$$tmp"; \
	if [ "$$reported" != "sketchybar-v$(version_core)" ]; then \
		echo "error: the artifact reports $$reported, expected sketchybar-v$(version_core)" >&2; \
		exit 1; \
	fi; \
	echo "verified $$reported"

install: build
	install -d "$(INSTALL_DIR)"
	install -m 0555 $(ODIR)/sketchybar "$(INSTALL_DIR)/sketchybar"

run: build
	./$(ODIR)/sketchybar

release-notes: _require_version
	@./scripts/changelog.sh notes "$(VERSION)"

release: _require_version
	APP_NAME="SketchyBar" REMOTE="$(REMOTE)" ./scripts/release.sh "$(VERSION)"

$(ODIR)/sketchybar: $(SRC)/sketchybar.c $(OBJ) | $(ODIR)
	$(CC) $(CFLAGS) $(VERSION_DEFS) $^ -o $@ $(LIBS)
	codesign -s "$(CODESIGN_IDENTITY)" $(if $(CODESIGN_ENTITLEMENTS),--entitlements $(CODESIGN_ENTITLEMENTS),) -f $@

$(ODIR)/%.o: $(SRC)/%.c $(HEADERS) | $(ODIR)
	$(CC) -c -o $@ $< $(CFLAGS) $(VERSION_DEFS)

$(ODIR)/%.om: $(SRC)/%.m $(HEADERS) | $(ODIR)
	$(CC) -c -o $@ $< $(CFLAGS) $(VERSION_DEFS)

$(ODIR):
	mkdir $(ODIR)

clean:
	rm -rf $(ODIR)
