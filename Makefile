CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra
LDFLAGS ?= -lm

TARGETS := boox_engine boox_tablet

.PHONY: all clean install-udev install-quirks

all: $(TARGETS)

boox_engine: boox_engine.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

boox_tablet: boox_tablet.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f $(TARGETS)

install-udev:
	@echo 'KERNEL=="uinput", MODE="0660", GROUP="uinput", OPTIONS+="static_node=uinput"' | sudo tee /etc/udev/rules.d/60-boox-uinput.rules
	sudo groupadd -f uinput
	sudo usermod -aG uinput "$$USER"
	sudo udevadm control --reload-rules && sudo udevadm trigger /dev/uinput
	@echo "Log out and log back in if /dev/uinput is not yet writable."

install-quirks:
	sudo mkdir -p /etc/libinput
	printf '[Boox Note Air EMR]\nMatchName=Boox Note Air EMR*\nAttrTabletSmoothing=0\n' | sudo tee /etc/libinput/local-overrides.quirks
