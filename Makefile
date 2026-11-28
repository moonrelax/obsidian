# N64 Emulator for PS4 — Makefile
# Supports both PS4 (OpenOrbis SDK) and PC (SDL2) targets.

# ============ Common ============
PROJECT   := n64emu
TITLE     := Obsidian N64
TITLE_ID  := OBSN64000
CONTENT_ID:= IV0000-OBSN64000-A0000000000000000
VERSION   := 01.00
SRCDIR    := src
INCDIR    := include
OBJDIR    := obj

SRCS_COMMON := \
	$(SRCDIR)/cpu/cpu.c \
	$(SRCDIR)/memory/bus.c \
	$(SRCDIR)/rcp/rcp.c \
	$(SRCDIR)/loader/loader.c \
	$(SRCDIR)/main.c

CFLAGS_COMMON := -I$(INCDIR) -Wall -Wextra -Wno-unused-parameter -O2

# ============ PS4 Target (OpenOrbis) ============
ifdef OO_PS4_TOOLCHAIN

CC_PS4     := $(OO_PS4_TOOLCHAIN)/bin/prospero-clang
LD_PS4     := $(OO_PS4_TOOLCHAIN)/bin/prospero-lld
ODIR_PS4   := $(OBJDIR)/ps4

CFLAGS_PS4 := $(CFLAGS_COMMON) \
	-DPLATFORM_PS4 \
	-I$(OO_PS4_TOOLCHAIN)/include \
	-I$(OO_PS4_TOOLCHAIN)/include/orbis \
	-target x86_64-pc-freebsd12-elf \
	-fPIC -funwind-tables

LDFLAGS_PS4 := \
	-L$(OO_PS4_TOOLCHAIN)/lib \
	-lkernel -lc -lSceVideoOut -lSceAudioOut -lScePad \
	-lSceSysmodule -lSceSystemService

SRCS_PS4 := $(SRCS_COMMON) $(SRCDIR)/platform/platform_ps4.c
OBJS_PS4 := $(patsubst $(SRCDIR)/%.c,$(ODIR_PS4)/%.o,$(SRCS_PS4))

.PHONY: ps4 clean-ps4

ps4: $(PROJECT).pkg

$(ODIR_PS4)/%.o: $(SRCDIR)/%.c
	@mkdir -p $(dir $@)
	$(CC_PS4) $(CFLAGS_PS4) -c $< -o $@

$(PROJECT).elf: $(OBJS_PS4)
	$(CC_PS4) $(CFLAGS_PS4) $(OBJS_PS4) -o $@ $(LDFLAGS_PS4)

$(PROJECT).oelf: $(PROJECT).elf
	$(OO_PS4_TOOLCHAIN)/bin/create-fself -in=$< -out=$@ --authinfo 000000000000000000000000001C004000FF000000000080000000000000000000

sce_sys/param.sfo:
	@mkdir -p sce_sys
	$(OO_PS4_TOOLCHAIN)/bin/PkgTool.Core sfo_new $@
	$(OO_PS4_TOOLCHAIN)/bin/PkgTool.Core sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(OO_PS4_TOOLCHAIN)/bin/PkgTool.Core sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value "$(VERSION)"
	$(OO_PS4_TOOLCHAIN)/bin/PkgTool.Core sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 0
	$(OO_PS4_TOOLCHAIN)/bin/PkgTool.Core sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value "gd"
	$(OO_PS4_TOOLCHAIN)/bin/PkgTool.Core sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value "$(CONTENT_ID)"
	$(OO_PS4_TOOLCHAIN)/bin/PkgTool.Core sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(OO_PS4_TOOLCHAIN)/bin/PkgTool.Core sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(OO_PS4_TOOLCHAIN)/bin/PkgTool.Core sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value "$(TITLE)"
	$(OO_PS4_TOOLCHAIN)/bin/PkgTool.Core sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value "$(TITLE_ID)"
	$(OO_PS4_TOOLCHAIN)/bin/PkgTool.Core sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value "$(VERSION)"

eboot.bin: $(PROJECT).oelf
	@cp $< $@

$(PROJECT).pkg: eboot.bin sce_sys/param.sfo sce_sys/icon0.png
	$(OO_PS4_TOOLCHAIN)/bin/PkgTool.Core pkg_build pkg.gp4 .

clean-ps4:
	rm -rf $(ODIR_PS4) $(PROJECT).elf $(PROJECT).oelf $(PROJECT).pkg eboot.bin sce_sys/param.sfo

# ============ PC Target (SDL2) ============
else

CC        := gcc
ODIR_PC   := $(OBJDIR)/pc

CFLAGS_PC := $(CFLAGS_COMMON) $(shell pkg-config --cflags sdl2 2>/dev/null) $(shell pkg-config --cflags libcurl 2>/dev/null)
LDFLAGS_PC := $(shell pkg-config --libs sdl2 2>/dev/null) $(shell pkg-config --libs libcurl 2>/dev/null) -lm

SRCS_PC := $(SRCS_COMMON) $(SRCDIR)/platform/platform_sdl.c $(SRCDIR)/menu/menu.c
OBJS_PC := $(patsubst $(SRCDIR)/%.c,$(ODIR_PC)/%.o,$(SRCS_PC))

.PHONY: pc clean

pc: $(PROJECT)

$(ODIR_PC)/%.o: $(SRCDIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS_PC) -c $< -o $@

$(PROJECT): $(OBJS_PC)
	$(CC) $(OBJS_PC) -o $@ $(LDFLAGS_PC)

clean:
	rm -rf $(ODIR_PC) $(PROJECT)

endif
