# xerotop-qt — convenience wrapper around the CMake/Qt build.
# `make install` does a normal DESTDIR-aware install; `make link` symlinks the
# release binary onto ~/.local/bin so a plain rebuild updates it.

PREFIX  ?= /usr/local
DESTDIR ?=
BUILD    = build
BIN      = $(BUILD)/cpp/app/xerotop-qt

# Static landing page (www/) -> the kabyhills box, served at xerotop.com via Cloudflare.
SITE_HOST ?= kh
SITE_ROOT ?= /srv/www/xerotop

.PHONY: build qt run restart install uninstall link unlink debug test clean deploy-site

# Default: optimized build of the bar with the in-process preferences window.
build: qt

qt:
	@test -f $(BUILD)/CMakeCache.txt || \
		cmake -S . -B $(BUILD) -DCMAKE_BUILD_TYPE=Release
	cmake --build $(BUILD) --parallel

# Build, then launch in the foreground.
run: qt
	./$(BIN)

# Rebuild and hot-swap the running bar.
restart: qt
	@$(BIN) --quit >/dev/null 2>&1 || true
	@for i in 1 2 3 4 5 6 7 8 9 10; do \
		pgrep -x xerotop-qt >/dev/null 2>&1 || break; \
		sleep 0.1; \
	done
	@if pgrep -x xerotop-qt >/dev/null 2>&1; then \
		pkill -x xerotop-qt; \
		sleep 0.2; \
	fi
	setsid ./$(BIN) >/dev/null 2>&1 < /dev/null &
	@echo "xerotop-qt restarted"

# Normal install: CMake owns the file list (binary, desktop entries, icon and
# license). DESTDIR-aware so packaging can stage it (the AUR PKGBUILD calls
# this from package()).
install: qt
	DESTDIR="$(DESTDIR)" cmake --install $(BUILD) --prefix "$(PREFIX)"

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/xerotop-qt
	rm -f $(DESTDIR)$(PREFIX)/share/applications/cc.xeron.xerotop-qt.desktop
	rm -f $(DESTDIR)$(PREFIX)/share/applications/cc.xeron.xerotop-qt-prefs.desktop
	rm -f $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/cc.xeron.xerotop-qt.svg
	rm -rf $(DESTDIR)$(PREFIX)/share/licenses/xerotop-qt

# Dev shortcut: symlink the release binary onto ~/.local/bin so a plain
# rebuild updates the running `xerotop-qt`.
link: build
	mkdir -p $(HOME)/.local/bin
	ln -sf $(CURDIR)/$(BIN) $(HOME)/.local/bin/xerotop-qt
	@echo "linked ~/.local/bin/xerotop-qt -> $(CURDIR)/$(BIN)"

unlink:
	rm -f $(HOME)/.local/bin/xerotop-qt

# Fast unoptimized build for iterating on logic.
debug:
	@test -f $(BUILD)/CMakeCache.txt || \
		cmake -S . -B $(BUILD) -DCMAKE_BUILD_TYPE=Debug
	cmake --build $(BUILD) --parallel

test: debug
	ctest --test-dir $(BUILD) --output-on-failure

clean:
	rm -rf $(BUILD)

# Mirror www/ to the server (--delete so renamed/removed assets don't linger)
# and restore SELinux labels so freshly-rsynced images don't 403.
deploy-site:
	rsync -avz --delete --rsync-path="sudo rsync" www/ $(SITE_HOST):$(SITE_ROOT)/
	ssh $(SITE_HOST) 'sudo restorecon -Rv $(SITE_ROOT)/'
	@echo "deployed www/ -> $(SITE_HOST):$(SITE_ROOT)  (https://xerotop.com)"
