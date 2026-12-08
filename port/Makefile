# Gene Wars native port. Build from an MSYS2 shell with the 32-bit MinGW toolchain:
#   make            (uses C:/msys64/mingw32 and SDL3 from D:/Dev/Tools/sdl3 by default)
MINGW   ?= /c/msys64/mingw32
SDL3    ?= /d/Dev/Tools/sdl3/SDL3-3.4.18/i686-w64-mingw32
CC      := $(MINGW)/bin/gcc
BUILD   := ../build
OUT     := $(BUILD)/gwport.exe

CFLAGS  := -pipe -m32 -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-parameter -I$(SDL3)/include
LDFLAGS := -pipe -m32 -g -Wl,--stack,16777216 -Wl,--large-address-aware \
           -Wl,--image-base,0x20000000 -Wl,--disable-dynamicbase
LIBS    := -L$(SDL3)/lib -lSDL3 -lwinmm

SRCS := $(wildcard src/*.c)
ASRCS := $(wildcard src/*.S)
OBJS := $(patsubst src/%.c,$(BUILD)/obj/%.o,$(SRCS)) $(patsubst src/%.S,$(BUILD)/obj/%.o,$(ASRCS))

all: $(OUT)

$(OUT): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)
	cp -u $(SDL3)/bin/SDL3.dll $(BUILD)/

$(BUILD)/obj/%.o: src/%.c src/*.h | $(BUILD)/obj
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/obj/%.o: src/%.S | $(BUILD)/obj
	$(CC) -pipe -m32 -c -o $@ $<

$(BUILD)/obj:
	mkdir -p $@

clean:
	rm -rf $(BUILD)/obj $(OUT)

.PHONY: all clean
