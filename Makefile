# Houston Tracker GBA - build with arm-none-eabi-gcc (no devkitPro needed)
CC       = arm-none-eabi-gcc
OBJCOPY  = arm-none-eabi-objcopy
CFLAGS   = -mcpu=arm7tdmi -marm -O2 -ffreestanding -fno-builtin \
           -Wall -Wextra -Wno-unused-parameter
LDFLAGS  = -nostdlib -T linker.ld

all: files/HoustonTrackerGBA.gba

build/htgba.elf: src/main.c src/crt0.s src/font.h src/notes.h linker.ld
	mkdir -p build
	$(CC) $(CFLAGS) $(LDFLAGS) src/crt0.s src/main.c -lgcc -o $@

files/HoustonTrackerGBA.gba: build/htgba.elf tools/fix_header.py
	mkdir -p files
	$(OBJCOPY) -O binary $< $@
	python3 tools/fix_header.py $@

clean:
	rm -rf build files/HoustonTrackerGBA.gba
