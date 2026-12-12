SHELL := /bin/bash
VERSION ?=
REMOTE ?= origin
INSTALL_DIR ?= $(HOME)/.local/bin

CFLAGS   = -std=c99 -Wall -O3 -ffast-math -fvisibility=hidden -fno-common

LIBS     = -framework Carbon \
					 -framework ApplicationServices \
					 -framework AppKit \
					 -framework QuartzCore \
					 -framework CoreAudio \
					 -framework CoreWLAN \
					 -framework CoreVideo \
					 -framework IOKit \
					 -F/System/Library/PrivateFrameworks \
					 -framework SkyLight \
					 -framework DisplayServices \
					 -framework MediaRemote

CODESIGN_IDENTITY ?= -
CODESIGN_ENTITLEMENTS ?= sketchybar.entitlements

ODIR     = bin
SRC      = src
RELDIR   = release

# Any header edit must rebuild every object, or incremental arch builds link
# stale ones. Mirrors tests/Makefile.
HEADERS = $(wildcard $(SRC)/*.h) $(wildcard $(SRC)/*/*.h)

_OBJ = alias.o background.o badge.o bar_item.o bar_item_subdomain.o bar_mouse.o custom_events.o device_events.o display_layout.o display_selection.o event.o graph.o hover.o shapes.o \
			 image.o mouse.o shadow.o font.o text.o text_markup.o message.o bar.o color.o \
			 window.o bar_manager.o display.o display_nsscreen.om group.o mach.o popup.o \
			 animation.o workspace.om volume.o slider.o power.o wifi.om media.om \
			 hotload.o app_windows.o layer.om surface.o context.o tooltip.o \
			 menubar_agent.om ring.o source_pid.om symbol.om

OBJ  = $(patsubst %, $(ODIR)/%, $(_OBJ))

# A release passes VERSION=2.25.0. These defines win over the defaults in
# src/sketchybar.c, so the version the binary prints and the tag always agree.
# A prerelease suffix is not part of the numbers.
version_core  = $(firstword $(subst -, ,$(VERSION)))
version_major = $(word 1,$(subst ., ,$(version_core)))
version_minor = $(word 2,$(subst ., ,$(version_core)))
version_patch = $(word 3,$(subst ., ,$(version_core)))
VERSION_DEFS  = $(if $(VERSION),-DMAJOR=$(version_major) -DMINOR=$(version_minor) -DPATCH=$(version_patch))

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

all: clean universal

build: clean universal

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
