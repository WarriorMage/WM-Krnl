CC = i686-elf-gcc
PROC_CLFLAGS = -T process.ld -nostdlib -ffreestanding -fno-pie -fno-stack-protector -O0 -Wall -Wextra -I../lib
LIBRARY = ../../build/lib/ar/lib.a

BUILD_DIR = ../../build/test_processes
BUILD_ELF := $(BUILD_DIR)/elf
BUILD_BIN := $(BUILD_DIR)/bin

.PHONY: all clean # Build even if an upto date file with the same name exists
.PRECIOUS: $(BUILD_ELF)/%.elf $(BUILD_BIN)/%.bin # don't delete thinking these are intermediates!

$(BUILD_ELF)/%.elf: src/%.c $(LIBRARY) process.ld
	@mkdir -p $(dir $@)
	$(CC) $(PROC_CLFLAGS) $< $(LIBRARY) -o $@ -g

$(BUILD_BIN)/%.bin: $(BUILD_ELF)/%.elf
	@mkdir -p $(dir $@)
	i686-elf-objcopy -O binary $< $@

process_%: $(BUILD_BIN)/process_%.bin;

all: $(patsubst src/process_%.c,process_%, $(wildcard src/process_*.c))

clean: 
	rm -rf $(BUILD_DIR)/
