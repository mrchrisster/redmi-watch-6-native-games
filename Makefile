CC      ?= arm-none-eabi-gcc
LD      ?= arm-none-eabi-ld
NM      ?= arm-none-eabi-nm

CFLAGS  := -mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 \
           -Os -Wall -Wextra -Isrc \
           -fno-math-errno -ffreestanding -fno-common -fno-builtin -nostdlib \
           -fno-jump-tables -fno-stack-protector -fno-unwind-tables \
           -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns \
           -fno-reorder-functions

LDFLAGS := -r -T src/rw6.ld

.PHONY: all clean check

all: apps/crown-breaker/cb_game.elf apps/store/rw6_store.elf check

apps/crown-breaker/cb_game.elf: src/rw6_breaker.c src/rw6_hotload.h src/platform/rw6/fw_3.200.085/miwear_system.h src/rw6.ld
	@mkdir -p apps/crown-breaker
	$(CC) $(CFLAGS) -DRW6_HOTLOAD_MODULE -c src/rw6_breaker.c -o /tmp/cb_game.o
	$(LD) $(LDFLAGS) /tmp/cb_game.o -o $@
	rm -f /tmp/cb_game.o

apps/store/rw6_store.elf: src/rw6_store.c src/platform/rw6/fw_3.200.085/miwear_system.h src/rw6.ld
	@mkdir -p apps/store
	$(CC) $(CFLAGS) -c src/rw6_store.c -o /tmp/rw6_store.o
	$(LD) $(LDFLAGS) /tmp/rw6_store.o -o $@
	rm -f /tmp/rw6_store.o

check:
	@for f in apps/crown-breaker/cb_game.elf apps/store/rw6_store.elf; do \
		undef=$$($(NM) -u $$f); \
		if [ -n "$$undef" ]; then \
			echo "ERROR: undefined symbols in $$f:" >&2; \
			echo "$$undef" >&2; \
			exit 1; \
		fi; \
		echo "OK: $$f has 0 undefined symbols"; \
	done

clean:
	rm -f /tmp/cb_game.o /tmp/rw6_store.o
