ifneq ($(KERNELRELEASE),)
obj-m := sbpipe.o
ccflags-y += -Werror
ifeq ($(BAD_WAIT),1)
ccflags-y += -DSBPIPE_BAD_WAIT
endif
else
KDIR ?= /lib/modules/$(shell uname -r)/build
CC ?= cc
TEST_CFLAGS := -std=c11 -O2 -g -Wall -Wextra -Werror -pthread
.PHONY: all module tests clean
all: module tests
module:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" W=1 BAD_WAIT=$(BAD_WAIT) modules
tests: tests/test_sbpipe tests/stress_sbpipe tests/kmsg_watch
tests/test_sbpipe: tests/test_sbpipe.c
	$(CC) $(TEST_CFLAGS) $< -o $@
tests/stress_sbpipe: tests/stress_sbpipe.c
	$(CC) $(TEST_CFLAGS) $< -o $@
tests/kmsg_watch: tests/kmsg_watch.c
	$(CC) $(TEST_CFLAGS) $< -o $@
clean:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" clean
	$(RM) tests/test_sbpipe tests/stress_sbpipe tests/kmsg_watch
endif
