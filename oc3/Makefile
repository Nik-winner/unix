obj-m += tsulab.o

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD := $(CURDIR)

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules
	$(CC) -Wall -Wextra -O2 -std=c11 -o client client.c

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
	rm -f client