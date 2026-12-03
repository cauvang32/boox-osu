CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra

ifeq ($(OS),Windows_NT)
EXE := .exe
PYTHON ?= python
TARGETS := boox_engine$(EXE)
ENGINE_LDFLAGS := -static -static-libgcc -luser32 -lwinmm -lws2_32 -lm
else
EXE :=
PYTHON ?= python3
TARGETS := boox_engine boox_tablet
ENGINE_LDFLAGS := -pthread -lm
endif

PREFIX_BIN := $(HOME)/.local/bin
APP_DIR := $(HOME)/.local/share/applications

.PHONY: all clean test install uninstall install-udev install-quirks

all: $(TARGETS)

boox_engine$(EXE): boox_engine.c boox_wacom.h
	$(CC) $(CFLAGS) -o $@ $< $(ENGINE_LDFLAGS)

boox_tablet: boox_tablet.c
	$(CC) $(CFLAGS) -o $@ $<

test: all
	./boox_engine$(EXE) --self-test
	$(PYTHON) -m unittest discover -s tests -v

install: all
ifneq ($(OS),Windows_NT)
	mkdir -p $(PREFIX_BIN) $(APP_DIR)
	chmod +x "$(CURDIR)/boox_gui.py" "$(CURDIR)/boox_overlay.py"
	ln -sfn "$(CURDIR)/boox_gui.py" "$(PREFIX_BIN)/boox-gui"
	printf '[Desktop Entry]\nName=Boox Tablet Studio\nComment=Low-latency Onyx Boox EMR bridge for osu!, Wacom/OTD, and drawing\nExec=$(CURDIR)/boox_gui.py\nPath=$(CURDIR)\nIcon=input-tablet\nTerminal=false\nType=Application\nCategories=Utility;Game;\n' > "$(APP_DIR)/boox-tablet-studio.desktop"
	@command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$(APP_DIR)" || true
	@echo "Installed: $(PREFIX_BIN)/boox-gui and $(APP_DIR)/boox-tablet-studio.desktop"
endif

uninstall:
ifneq ($(OS),Windows_NT)
	rm -f "$(PREFIX_BIN)/boox-gui" "$(APP_DIR)/boox-tablet-studio.desktop"
	@command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$(APP_DIR)" || true
endif

clean:
	rm -f boox_engine boox_engine.exe boox_tablet

install-udev:
	printf "uinput\nuhid\n" | sudo tee /etc/modules-load.d/uinput.conf >/dev/null
	sudo modprobe uinput uhid
	printf '%s\n' \
	  'KERNEL=="uinput", SUBSYSTEM=="misc", OPTIONS+="static_node=uinput", TAG+="uaccess", MODE="0660", GROUP="uinput"' \
	  'KERNEL=="uhid", SUBSYSTEM=="misc", TAG+="uaccess", MODE="0660", GROUP="uinput"' \
	  'SUBSYSTEM=="hidraw", KERNELS=="0003:056A:037B.*", TAG+="uaccess", MODE="0660", GROUP="uinput"' \
	  | sudo tee /etc/udev/rules.d/60-boox-uinput.rules >/dev/null
	sudo groupadd -f uinput
	sudo usermod -aG uinput "$$USER"
	sudo udevadm control --reload-rules && sudo udevadm trigger /dev/uinput /dev/uhid
	@echo "Log out and log back in if /dev/uinput or /dev/uhid is not yet writable."

install-quirks:
	sudo mkdir -p /etc/libinput
	printf '[Boox Note Air EMR]\nMatchName=Boox Note Air EMR*\nAttrTabletSmoothing=0\n' | sudo tee /etc/libinput/local-overrides.quirks
