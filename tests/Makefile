# Source-seam test for lazy item-window allocation.
#
#   make test        compile and run
#   make test-asan   same, under AddressSanitizer and UndefinedBehaviorSanitizer
#   make clean       remove both build directories
#
# The test links the bar sources directly and drives the production callers in
# process. It opens real windows far offscreen and closes them again; it never
# starts the mach server, reads a config, activates a panel or touches a running
# bar. It asserts which items own a window, not anything about pixels, latency
# or presentation. Sanitizer builds use their own object and binary directories,
# so a sanitized run can never reuse objects from a plain one.
SRC ?= ../src
ODIR ?= obj
BIN ?= bin
CFLAGS ?= -std=c99 -Wall -g -O0 -fvisibility=hidden -fno-common \
          -target $(shell uname -m)-apple-macos11 -I$(SRC)
LIBS = -framework Carbon \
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

_OBJ = alias.o background.o badge.o bar_item.o bar_item_subdomain.o bar_mouse.o custom_events.o device_events.o display_layout.o event.o graph.o hover.o \
       image.o mouse.o shadow.o font.o text.o text_markup.o message.o bar.o color.o \
       window.o bar_manager.o display.o display_selection.o display_nsscreen.om group.o mach.o \
       popup.o animation.o workspace.om volume.o slider.o power.o wifi.om \
       media.om hotload.o app_windows.o layer.om surface.o context.o \
       menubar_agent.om ring.o shapes.o symbol.om source_pid.om tooltip.o
OBJ = $(patsubst %, $(ODIR)/%, $(_OBJ))

# Any header edit must rebuild every object, or the tests link stale ones.
# Wildcards (not the main makefile's $(SRC)/%.h) so a source without a header
# and the misc/ headers both work.
HEADERS = $(wildcard $(SRC)/*.h) $(wildcard $(SRC)/*/*.h)

.PHONY: test test-asan clean
test: $(BIN)/lazy-item-windows-test $(BIN)/markup-test $(BIN)/display-selector-test $(BIN)/side-bar-rotation-test
	$(BIN)/lazy-item-windows-test
	$(BIN)/markup-test
	$(BIN)/display-selector-test
	$(BIN)/side-bar-rotation-test

# Separate directories, so this never links objects built without the sanitizers.
test-asan:
	$(MAKE) ODIR=obj-asan BIN=bin-asan \
	        CFLAGS="$(CFLAGS) -fsanitize=address -fsanitize=undefined -fno-omit-frame-pointer" test

$(BIN)/lazy-item-windows-test: $(ODIR)/lazy_item_windows_test.o $(ODIR)/test_stubs.o $(OBJ) | $(BIN)
	$(CC) $(CFLAGS) -o $@ $^ $(LIBS)

$(BIN)/markup-test: $(ODIR)/markup_test.o $(ODIR)/test_stubs.o $(OBJ) | $(BIN)
	$(CC) $(CFLAGS) -o $@ $^ $(LIBS)

$(BIN)/display-selector-test: $(ODIR)/display_selector_test.o $(ODIR)/test_stubs.o $(OBJ) | $(BIN)
	$(CC) $(CFLAGS) -o $@ $^ $(LIBS)

$(BIN)/side-bar-rotation-test: $(ODIR)/side_bar_rotation_test.o $(ODIR)/test_stubs.o $(OBJ) | $(BIN)
	$(CC) $(CFLAGS) -o $@ $^ $(LIBS)

$(ODIR)/side_bar_rotation_test.o: side_bar_rotation_test.c test_stubs.h $(HEADERS) | $(ODIR)
	$(CC) -c -o $@ $< $(CFLAGS)

$(ODIR)/display_selector_test.o: display_selector_test.c test_stubs.h $(HEADERS) | $(ODIR)
	$(CC) -c -o $@ $< $(CFLAGS)

$(ODIR)/lazy_item_windows_test.o: lazy_item_windows_test.c test_stubs.h $(HEADERS) | $(ODIR)
	$(CC) -c -o $@ $< $(CFLAGS)

$(ODIR)/markup_test.o: markup_test.c test_stubs.h $(HEADERS) | $(ODIR)
	$(CC) -c -o $@ $< $(CFLAGS)

$(ODIR)/test_stubs.o: test_stubs.c test_stubs.h $(HEADERS) | $(ODIR)
	$(CC) -c -o $@ $< $(CFLAGS)

$(ODIR)/%.o: $(SRC)/%.c $(HEADERS) | $(ODIR)
	$(CC) -c -o $@ $< $(CFLAGS)

$(ODIR)/%.om: $(SRC)/%.m $(HEADERS) | $(ODIR)
	$(CC) -c -o $@ $< $(CFLAGS)

$(ODIR) $(BIN):
	mkdir -p $@

clean:
	rm -rf $(ODIR) $(BIN) obj-asan bin-asan
