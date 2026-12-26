CC ?= cc
CFLAGS ?= -O2
WARN = -std=c11 -Wall -Wextra -Werror -pedantic -Iinclude
OUT = ../build/ps
.PHONY: all arm check
all: $(OUT)/loopback
$(OUT)/loopback: src/uba_tx.c test/loopback.c include/uba_tx.h include/uba_contract.h
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(WARN) src/uba_tx.c test/loopback.c -o $@
$(OUT)/pages: src/uba_pages.c test/pages.c include/uba_pages.h include/uba_tx.h include/uba_contract.h
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(WARN) src/uba_pages.c test/pages.c -o $@
$(OUT)/idle_pages: src/uba_pages.c test/idle_pages.c include/uba_pages.h include/uba_tx.h include/uba_contract.h
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(WARN) src/uba_pages.c test/idle_pages.c -o $@
$(OUT)/capture: src/uba_capture.c test/capture.c include/uba_capture.h include/uba_contract.h include/uba_pages.h include/uba_tx.h
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(WARN) src/uba_capture.c test/capture.c -o $@
$(OUT)/window: src/uba_window.c src/uba_policy.c src/uba_stats.c src/uba_capture.c src/uba_pages.c test/window.c include/uba_window.h include/uba_policy.h include/uba_contract.h include/uba_stats.h include/uba_pages.h include/uba_capture.h
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(WARN) src/uba_window.c src/uba_policy.c src/uba_stats.c src/uba_capture.c src/uba_pages.c test/window.c -o $@
check: $(OUT)/pages $(OUT)/idle_pages $(OUT)/capture $(OUT)/window
	$(OUT)/window
	$(OUT)/pages
	$(OUT)/capture
CROSS_COMPILE ?= arm-linux-gnueabi-
arm:
	mkdir -p $(OUT)
	$(CROSS_COMPILE)gcc $(CFLAGS) $(WARN) -march=armv7-a -c src/uba_tx.c -o $(OUT)/uba_tx.arm.o
