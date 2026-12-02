# make's built-in defaults (CC=cc, LD=ld) would win over ?=, so override them explicitly.
ifeq ($(origin CC),default)
CC      := arm-none-eabi-gcc
endif
ifeq ($(origin LD),default)
LD      := arm-none-eabi-ld
endif
NM      ?= arm-none-eabi-nm
OBJDUMP ?= arm-none-eabi-objdump
HOSTCC  ?= gcc

CFLAGS  := -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 \
           -Os -Wall -Wextra -Isrc \
           -fno-math-errno -ffreestanding -fno-common -fno-builtin -nostdlib \
           -fno-jump-tables -fno-stack-protector -fno-unwind-tables \
           -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns \
           -fno-reorder-functions

LDFLAGS := -r -T src/rw6.ld

.PHONY: all clean check sim

all: apps/crown-breaker/cb_game.elf apps/sunset-reef/sr_host.elf apps/sunset-reef/sr_game.elf apps/store/rw6_store.elf check

apps/crown-breaker/cb_game.elf: src/rw6_breaker.c src/rw6_hotload.h src/platform/rw6/fw_3.200.085/miwear_system.h src/rw6.ld
	@mkdir -p apps/crown-breaker
	$(CC) $(CFLAGS) -DRW6_HOTLOAD_MODULE -c src/rw6_breaker.c -o /tmp/cb_game.o
	$(LD) $(LDFLAGS) /tmp/cb_game.o -o $@
	rm -f /tmp/cb_game.o

apps/sunset-reef/sr_host.elf: src/sr_host.c src/rw6_hotload.h src/platform/rw6/fw_3.200.085/miwear_system.h src/rw6.ld
	@mkdir -p apps/sunset-reef
	$(CC) $(CFLAGS) -c src/sr_host.c -o /tmp/sr_host.o
	$(LD) $(LDFLAGS) /tmp/sr_host.o -o $@
	rm -f /tmp/sr_host.o

SR_SRCS := src/rw6_fishing.c $(wildcard src/sr/*.h) src/sr_splash_data.h

apps/sunset-reef/sr_game.elf: $(SR_SRCS) src/rw6_hotload.h src/platform/rw6/fw_3.200.085/miwear_system.h src/rw6.ld
	@mkdir -p apps/sunset-reef
	$(CC) $(CFLAGS) -DRW6_HOTLOAD_MODULE -c src/rw6_fishing.c -o /tmp/sr_game.o
	$(LD) $(LDFLAGS) /tmp/sr_game.o -o $@
	rm -f /tmp/sr_game.o

apps/store/rw6_store.elf: src/rw6_store.c src/platform/rw6/fw_3.200.085/miwear_system.h src/rw6.ld
	@mkdir -p apps/store
	$(CC) $(CFLAGS) -c src/rw6_store.c -o /tmp/rw6_store.o build/sr_sim
	$(LD) $(LDFLAGS) /tmp/rw6_store.o -o $@
	rm -f /tmp/rw6_store.o

check:
	@for f in apps/crown-breaker/cb_game.elf apps/sunset-reef/sr_host.elf apps/sunset-reef/sr_game.elf apps/store/rw6_store.elf; do \
		undef=$$($(NM) -u $$f); \
		if [ -n "$$undef" ]; then \
			echo "ERROR: undefined symbols in $$f:" >&2; \
			echo "$$undef" >&2; \
			exit 1; \
		fi; \
		echo "OK: $$f has 0 undefined symbols"; \
		bad=$$($(OBJDUMP) -r $$f | grep -cE 'rel\.rodata|THM_CALL'); \
		if [ "$$bad" != "0" ]; then \
			echo "ERROR: $$f has $$bad .rel.rodata / R_ARM_THM_CALL relocations" >&2; \
			exit 1; \
		fi; \
		echo "OK: $$f has 0 .rel.rodata / R_ARM_THM_CALL relocations"; \
	done

# Host simulator: renders frames (PPM) + synthesizes the WAVs on a PC.
#   make sim && build/sr_sim out tour|demo|audio
sim: build/sr_sim

build/sr_sim: sim/sr_sim.c sim/sim_fw.h $(SR_SRCS)
	@mkdir -p build
	$(HOSTCC) -O2 -Wall -Wextra -Wno-unused-function -DRW6_SIM -Isrc -Isim sim/sr_sim.c -o $@ -lm

clean:
	rm -f /tmp/cb_game.o /tmp/sr_host.o /tmp/sr_game.o /tmp/rw6_store.o
