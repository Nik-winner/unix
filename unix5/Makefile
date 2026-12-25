obj-m += zeroblk.o

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

.PHONY: all modules clean load unload

all: modules zero_test

modules:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

zero_test: zero_test.c
	gcc -o $@ $<

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
	rm -f zero_test

load: all
	sudo insmod zeroblk.ko
	@major=$$(awk '$$2=="zeroblk"{print $$1}' /proc/devices); \
	 [ -e /dev/zeroblk ] || sudo mknod /dev/zeroblk b $$major 0; \
	 sudo chmod 666 /dev/zeroblk; \
	 ls -l /dev/zeroblk

unload:
	-sudo rmmod zeroblk
	-sudo rm -f /dev/zeroblk