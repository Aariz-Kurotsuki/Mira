VERSION := 0.1.0
CC ?= cc
PKG_CONFIG ?= pkg-config

WARN := -Wall -Wextra -Wshadow -Wformat=2 -Wstrict-prototypes \
        -Wmissing-prototypes -Wpointer-arith -Wcast-qual -Wwrite-strings -Wundef
CFLAGS ?= -O2 -g
BASE_CFLAGS := -Isrc -D_POSIX_C_SOURCE=200809L -D_XOPEN_SOURCE=700 -D_FILE_OFFSET_BITS=64 \
               -DMIRA_VERSION=\"$(VERSION)\" -std=c99 $(WARN)
ifneq ($(filter -O%,$(CFLAGS)),)
BASE_CFLAGS += $(CFLAGS)
endif

CORE_SRC := src/core/mira.c
CORE_HDR := src/core/mira.h
GTK_CFLAGS := $(shell $(PKG_CONFIG) --cflags gtk+-3.0 2>/dev/null)
GTK_LIBS := $(shell $(PKG_CONFIG) --libs gtk+-3.0 2>/dev/null)
HAVE_GTK := $(shell $(PKG_CONFIG) --exists gtk+-3.0 2>/dev/null && echo 1)

ifneq ($(HAVE_GTK),)
UI_SRC := src/ui/mira_ui.c
UI_CFLAGS := $(GTK_CFLAGS) -DMIRA_HAVE_UI=1
UI_LIBS := $(GTK_LIBS) -lm -pthread
else
UI_SRC := src/ui/mira_ui_stub.c
UI_CFLAGS := -DMIRA_HAVE_UI=0
UI_LIBS :=
endif

# Live wallpaper engine (Wayland layer-shell client; libc + libm + wayland-client)
WAYLAND_CFLAGS := $(shell $(PKG_CONFIG) --cflags wayland-client 2>/dev/null)
WAYLAND_LIBS := $(shell $(PKG_CONFIG) --libs wayland-client 2>/dev/null)
HAVE_WAYLAND := $(shell $(PKG_CONFIG) --exists wayland-client 2>/dev/null && command -v wayland-scanner >/dev/null 2>&1 && echo 1)
PROTO_DIR := build/protocol
PROTO_H := $(PROTO_DIR)/wlr-layer-shell-unstable-v1-client-protocol.h
PROTO_C := $(PROTO_DIR)/wlr-layer-shell-unstable-v1-protocol.c
PROTO_XDG_H := $(PROTO_DIR)/xdg-shell-client-protocol.h
PROTO_XDG_C := $(PROTO_DIR)/xdg-shell-protocol.c

LIVE_COMMON_SRC := src/live/font.c src/live/scene.c src/live/render.c
ifneq ($(HAVE_WAYLAND),)
LIVE_SRC := $(LIVE_COMMON_SRC) src/live/wayland.c $(PROTO_C) $(PROTO_XDG_C)
LIVE_CFLAGS := $(WAYLAND_CFLAGS) -isystem $(PROTO_DIR) -DMIRA_HAVE_LIVE=1
LIVE_LIBS := $(WAYLAND_LIBS) -lm
else
LIVE_SRC := $(LIVE_COMMON_SRC) src/live/wayland_stub.c
LIVE_CFLAGS := -DMIRA_HAVE_LIVE=0
LIVE_LIBS := -lm
endif
LIVE_HDR := src/live/live.h

all: atlas-bg

atlas-bg: $(CORE_SRC) $(UI_SRC) $(LIVE_SRC) src/main.c $(CORE_HDR) src/ui/mira_ui.h $(LIVE_HDR) $(PROTO_H) $(PROTO_XDG_C)
	$(CC) $(BASE_CFLAGS) $(UI_CFLAGS) $(LIVE_CFLAGS) -o $@ src/main.c $(CORE_SRC) $(UI_SRC) $(LIVE_SRC) $(UI_LIBS) $(LIVE_LIBS)

$(PROTO_DIR):
	mkdir -p $(PROTO_DIR)

$(PROTO_H): protocol/wlr-layer-shell-unstable-v1.xml | $(PROTO_DIR)
	wayland-scanner client-header $< $@

$(PROTO_C): protocol/wlr-layer-shell-unstable-v1.xml $(PROTO_H) | $(PROTO_DIR)
	wayland-scanner private-code $< $@

$(PROTO_XDG_H): protocol/xdg-shell.xml | $(PROTO_DIR)
	wayland-scanner client-header $< $@

$(PROTO_XDG_C): protocol/xdg-shell.xml $(PROTO_XDG_H) | $(PROTO_DIR)
	wayland-scanner private-code $< $@

tests/test_core: tests/test_core.c $(CORE_SRC) $(CORE_HDR)
	$(CC) $(BASE_CFLAGS) -o $@ tests/test_core.c $(CORE_SRC)

tests/test_live: tests/test_live.c $(LIVE_COMMON_SRC) $(CORE_SRC) $(CORE_HDR) $(LIVE_HDR)
	$(CC) $(BASE_CFLAGS) -Isrc/live -o $@ tests/test_live.c $(LIVE_COMMON_SRC) $(CORE_SRC) -lm

test: tests/test_core tests/test_live
	./tests/test_core
	./tests/test_live

run: atlas-bg
	./atlas-bg --ui

PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
APPDIR ?= $(DATADIR)/applications
ICONDIR ?= $(DATADIR)/icons/hicolor/scalable/apps

install: atlas-bg
	install -Dm755 atlas-bg "$(DESTDIR)$(BINDIR)/atlas-bg"
	install -d "$(DESTDIR)$(APPDIR)"
	sed 's|@BINDIR@|$(BINDIR)|g' data/mira.desktop.in > "$(DESTDIR)$(APPDIR)/mira.desktop"
	chmod 644 "$(DESTDIR)$(APPDIR)/mira.desktop"
	install -Dm644 data/atlas-bg.svg "$(DESTDIR)$(ICONDIR)/atlas-bg.svg"
	@if [ -z "$(DESTDIR)" ]; then \
	  if command -v update-desktop-database >/dev/null 2>&1; then \
	    update-desktop-database "$(APPDIR)" >/dev/null 2>&1 || true; \
	  fi; \
	  if command -v gtk-update-icon-cache >/dev/null 2>&1; then \
	    gtk-update-icon-cache -f -t "$(DATADIR)/icons/hicolor" >/dev/null 2>&1 || true; \
	  fi; \
	fi

uninstall:
	rm -f "$(DESTDIR)$(BINDIR)/atlas-bg" \
	      "$(DESTDIR)$(APPDIR)/mira.desktop" "$(DESTDIR)$(APPDIR)/atlas-bg.desktop" \
	      "$(DESTDIR)$(ICONDIR)/atlas-bg.svg"
	@if [ -z "$(DESTDIR)" ]; then \
	  if command -v update-desktop-database >/dev/null 2>&1; then \
	    update-desktop-database "$(APPDIR)" >/dev/null 2>&1 || true; \
	  fi; \
	  if command -v gtk-update-icon-cache >/dev/null 2>&1; then \
	    gtk-update-icon-cache -f -t "$(DATADIR)/icons/hicolor" >/dev/null 2>&1 || true; \
	  fi; \
	fi

clean:
	rm -f atlas-bg tests/test_core tests/test_live
	rm -rf build

.PHONY: all test run install uninstall clean
