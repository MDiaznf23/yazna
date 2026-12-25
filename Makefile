CC      ?= gcc
PREFIX  ?= /usr/local
PKGS     = xcb xcb-randr xcb-shape xcb-xfixes xcb-composite xcb-damage xcb-screensaver xcb-xkb xcb-xtest xkbcommon-x11 dbus-1 libjpeg cairo cairo-xcb pangocairo luajit
CFLAGS  ?= -O2
WARN     = -std=gnu11 -Wall -Wextra
INC      = $(shell pkg-config --cflags $(PKGS))
LIBS     = $(shell pkg-config --libs $(PKGS)) -lm -ldl -lpam
SRC      = $(wildcard src/*.c)
OBJ      = $(SRC:src/%.c=build/%.o)
DOBJ     = $(SRC:src/%.c=build/debug/%.o)

yazna: $(OBJ)
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $@

build/%.o: src/%.c src/yazna.h Makefile | check
	@mkdir -p build
	$(CC) $(WARN) $(CFLAGS) $(INC) -c $< -o $@

# ASan/UBSan hanya untuk mencari bug; RAM-nya berkali lipat, jangan dipakai harian.
debug: yazna-debug
yazna-debug: $(DOBJ)
	$(CC) -fsanitize=address,undefined $^ $(LIBS) -o $@
build/debug/%.o: src/%.c src/yazna.h Makefile | check
	@mkdir -p build/debug
	$(CC) $(WARN) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(INC) -c $< -o $@

build/api.o build/debug/api.o: $(wildcard runtime/*.lua)

check:
	@pkg-config --exists --print-errors $(PKGS) || { echo; echo "Library belum lengkap, lihat bagian Install di README.md."; exit 1; }

test: yazna
	sh tests/run.sh ./yazna

install: yazna
	install -Dm755 yazna $(DESTDIR)$(PREFIX)/bin/yazna
	install -d $(DESTDIR)$(PREFIX)/share/yazna
	install -m644 examples/*.lua $(DESTDIR)$(PREFIX)/share/yazna/
	install -d $(DESTDIR)$(PREFIX)/share/yazna/icons
	install -m644 examples/icons/* $(DESTDIR)$(PREFIX)/share/yazna/icons/

clean:
	rm -rf build yazna yazna-debug

.PHONY: check debug test install clean
