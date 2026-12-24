# Gene Wars native port. Build from PowerShell (see README) or an MSYS2 shell
# with the 32-bit MinGW toolchain:
#   make            (uses C:/msys64/mingw32 and SDL3 from D:/Dev/Tools/sdl3 by default)
#
# The executable is the port's runtime glue (src/) plus the rewritten
# functions from engine/ (EngineRewrite), linked to the game's own data and code through
# symbols generated from docs/gw_v11_symbols.md.
MINGW   ?= /c/msys64/mingw32
SDL3    ?= /d/Dev/Tools/sdl3/SDL3-3.4.18/i686-w64-mingw32
PYTHON  ?= py -3.11
CC      := $(MINGW)/bin/gcc
CXX     := $(MINGW)/bin/g++
# make dist: the build for players - no console window (Windows subsystem),
# no debug info, own object folder; packaged into dist/GWPort with
# SDL3.dll and README.txt (never any game files). Logs are still written.
DIST    ?= 0
ifeq ($(DIST),1)
BUILD   := build-dist
else
BUILD   := build
endif
OUT    := $(BUILD)/gwport.exe
ER      := engine
SYMS    := docs/gw_v11_symbols.md
GEN     := $(BUILD)/gen

CFLAGS   := -pipe -m32 -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-parameter -I$(SDL3)/include \
            -I$(ER)/bfsoundlib/include
CXXFLAGS := -pipe -m32 -std=gnu++17 -O2 -g -Wall -Wextra -Wno-unused-parameter -fno-exceptions -fno-rtti \
            -I$(ER)/bflibrary/include -I$(SDL3)/include
LDFLAGS  := -pipe -m32 -g -Wl,--stack,16777216 -Wl,--large-address-aware \
            -Wl,--image-base,0x20000000 -Wl,--disable-dynamicbase
ifeq ($(DIST),1)
CFLAGS   := $(filter-out -g,$(CFLAGS))
CXXFLAGS := $(filter-out -g,$(CXXFLAGS))
LDFLAGS  := $(filter-out -g,$(LDFLAGS)) -mwindows -s
endif
LIBS     := -L$(SDL3)/lib -lSDL3 -lwinmm -lgdi32 -lole32 -luuid -lshell32 -lws2_32

# EngineRewrite sources that hold rewritten functions (the symbol file says
# which functions each one replaces)
ER_SRCS := \
    bflibrary/src/x86-win-sdl/sscreen.cpp \
    bflibrary/src/x86-win-sdl/spalette.cpp \
    bflibrary/src/x86-win-sdl/swindows.cpp     bio/src/mapdisp.cpp bio/src/map.cpp bio/src/pathfind.cpp
ER_CSRCS := bflibrary/src/general/poly_setup.c \
    bfsoundlib/src/x86-win-sdl/ail_sdl.c bfsoundlib/src/x86-win-sdl/cd_mp3.c

SRCS  := $(wildcard src/*.c)
ASRCS := $(wildcard src/*.S)
OBJS  := $(patsubst src/%.c,$(BUILD)/obj/%.o,$(SRCS)) $(patsubst src/%.S,$(BUILD)/obj/%.o,$(ASRCS)) \
         $(patsubst %.cpp,$(BUILD)/obj/er/%.o,$(ER_SRCS)) $(patsubst %.c,$(BUILD)/obj/er/%.o,$(ER_CSRCS)) $(BUILD)/obj/gwport_res.o          $(BUILD)/obj/gwv11_calls.o

all: $(OUT)

$(OUT): $(OBJS) $(GEN)/gwv11_syms.ld
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(GEN)/gwv11_syms.ld $(LIBS)
	cp -u $(SDL3)/bin/SDL3.dll $(BUILD)/

# version.h: the git tag of this commit (v0.X.Y: X = major milestones, Y = commits
# since), or <tag>-<n>-g<hash> past it; rewritten only when it changes
VERSION := $(shell git describe --tags --always 2>/dev/null || echo unknown)
$(GEN)/version.h: FORCE | $(GEN)
	@echo '#define GWPORT_VERSION "$(VERSION)"' > $@.tmp
	@cmp -s $@.tmp $@ && rm $@.tmp || mv $@.tmp $@

FORCE:

# the launcher shows the short changelog; the full one goes into the release
$(GEN)/changelog.h: res/changelog_short.md tools/changelog2h.py | $(GEN)
	$(PYTHON) -I tools/changelog2h.py $< $@

$(BUILD)/obj/launcher.o: $(GEN)/changelog.h
$(BUILD)/obj/launcher.o $(BUILD)/obj/main.o: $(GEN)/version.h
$(BUILD)/obj/launcher.o $(BUILD)/obj/main.o: CFLAGS += -I$(GEN)

$(GEN)/gwv11_syms.ld $(GEN)/gwv11_calls.S: $(SYMS) tools/gen_gwlink.py | $(GEN)
	$(PYTHON) -I tools/gen_gwlink.py $(SYMS) $(GEN)/gwv11_syms.ld $(GEN)/gwv11_calls.S

$(BUILD)/obj/gwv11_calls.o: $(GEN)/gwv11_calls.S | $(BUILD)/obj
	$(CC) -pipe -m32 -c -o $@ $<

$(BUILD)/obj/%.o: src/%.c src/*.h | $(BUILD)/obj
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/obj/%.o: src/%.S | $(BUILD)/obj
	$(CC) -pipe -m32 -c -o $@ $<

# the icon (res/gwport.rc -> a COFF object linked into gwport.exe)
$(BUILD)/obj/gwport_res.o: res/gwport.rc res/gwport.ico | $(BUILD)/obj
	$(MINGW)/bin/windres -F pe-i386 -I res -i $< -o $@

# bio (game classes) needs the other EngineRewrite libraries' headers; most of
# its functions are still empty stubs, hence -Wno-return-type
$(BUILD)/obj/er/bio/%.o: CXXFLAGS += -I$(ER)/bio/include -I$(ER)/bfmydraw/include     -I$(ER)/bfsoundlib/include -I$(ER)/bfnet2lib/include -I$(ER)/smacklib/include     -Wno-return-type -Wno-overloaded-virtual

$(BUILD)/obj/er/%.o: $(ER)/%.cpp $(wildcard $(ER)/bflibrary/include/*.h) $(wildcard $(ER)/bflibrary/src/x86-win-sdl/*.h) \
                     $(wildcard $(ER)/bflibrary/src/x86-win-sdl/shaders/*.h)
	mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(BUILD)/obj/er/%.o: $(ER)/%.c $(wildcard $(ER)/bflibrary/include/*.h)
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -I$(ER)/bflibrary/include -c -o $@ $<

$(BUILD)/obj $(GEN):
	mkdir -p $@

DISTDIR := dist/GWPort

dist:
	$(MAKE) DIST=1 all
	# keep the settings (gwport.ini) of the dist folder across the rebuild
	-cp $(DISTDIR)/gwport.ini build-dist/gwport.ini.keep 2>/dev/null
	rm -rf $(DISTDIR)
	mkdir -p $(DISTDIR)
	-mv build-dist/gwport.ini.keep $(DISTDIR)/gwport.ini 2>/dev/null
	cp build-dist/gwport.exe build-dist/SDL3.dll $(DISTDIR)/
	cp res/release-readme.txt $(DISTDIR)/README.txt
	cp res/OFL-Audiowide.txt $(DISTDIR)/OFL-Audiowide.txt
	cp res/LICENSE-GWRecomp.txt $(DISTDIR)/LICENSE-GWRecomp.txt
	cp CHANGELOG.md $(DISTDIR)/CHANGELOG.txt

clean:
	rm -rf $(BUILD)/obj $(GEN) $(OUT)

.PHONY: all clean dist FORCE
