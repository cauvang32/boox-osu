CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra

ifeq ($(OS),Windows_NT)
EXE := .exe
PYTHON ?= python
TARGETS := boox_engine$(EXE)
ENGINE_LDFLAGS := -static -static-libgcc -luser32 -lwinmm -lm
else
EXE :=
PYTHON ?= python3
TARGETS := boox_engine boox_tablet
ENGINE_LDFLAGS := -lm
endif

.PHONY: all clean test install-udev install-quirks

all: $(TARGETS)

boox_engine$(EXE): boox_engine.c
	$(CC) $(CFLAGS) -o $@ $< $(ENGINE_LDFLAGS)

boox_tablet: boox_tablet.c
	$(CC) $(CFLAGS) -o $@ $<

test: all
	./boox_engine$(EXE) --self-test
	$(PYTHON) -m unittest discover -s tests -v

clean:
	rm -f boox_engine boox_engine.exe boox_tablet

install-udev:
	@echo 'KERNEL=="uinput", MODE="0660", GROUP="uinput", OPTIONS+="static_node=uinput"' | sudo tee /etc/udev/rules.d/60-boox-uinput.rules
	sudo groupadd -f uinput
	sudo usermod -aG uinput "$$USER"
	sudo udevadm control --reload-rules && sudo udevadm trigger /dev/uinput
	@echo "Log out and log back in if /dev/uinput is not yet writable."

install-quirks:
	sudo mkdir -p /etc/libinput
	printf '[Boox Note Air EMR]\nMatchName=Boox Note Air EMR*\nAttrTabletSmoothing=0\n' | sudo tee /etc/libinput/local-overrides.quirks
