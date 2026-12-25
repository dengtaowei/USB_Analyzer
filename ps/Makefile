CC ?= cc
CFLAGS ?= -O2
WARN = -std=c11 -Wall -Wextra -Werror -pedantic -Iinclude
OUT = ../build/ps
.PHONY: all arm check
all: $(OUT)/loopback
$(OUT)/loopback: src/uba_tx.c test/loopback.c include/uba_tx.h
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(WARN) src/uba_tx.c test/loopback.c -o $@
$(OUT)/pages: src/uba_pages.c test/pages.c include/uba_pages.h include/uba_tx.h
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(WARN) src/uba_pages.c test/pages.c -o $@
$(OUT)/idle_pages: src/uba_pages.c test/idle_pages.c include/uba_pages.h include/uba_tx.h
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(WARN) src/uba_pages.c test/idle_pages.c -o $@
check: $(OUT)/pages $(OUT)/idle_pages
	$(OUT)/pages
CROSS_COMPILE ?= arm-linux-gnueabi-
arm:
	mkdir -p $(OUT)
	$(CROSS_COMPILE)gcc $(CFLAGS) $(WARN) -march=armv7-a -c src/uba_tx.c -o $(OUT)/uba_tx.arm.o
