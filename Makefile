# ZonaFilme PS4 (ZNFL00001) — OpenOrbis PS4 Toolchain + PacBrew Portlibs Makefile
# Usage:
#   export OO_PS4_TOOLCHAIN=/opt/OpenOrbis/PS4Toolchain
#   make pkg

OO_PS4_TOOLCHAIN ?= /opt/OpenOrbis/PS4Toolchain
PORTLIBS         ?= $(OO_PS4_TOOLCHAIN)/portlibs

TITLE_ID   := ZNFL00001
CONTENT_ID := IV0000-ZNFL00001_00-ZONAFILMEPS4HBRW
TARGET_ELF := build/zonafilme.elf
TARGET_BIN := pkg/eboot.bin
TARGET_PKG := ZonaFilme-PS4.pkg

CXX          := clang++
LD           := ld.lld
CREATE_FSELF := $(OO_PS4_TOOLCHAIN)/bin/linux/create-fself
PKG_TOOL     := $(OO_PS4_TOOLCHAIN)/bin/linux/PkgTool.Core
PYTHON       := python3

SRCS := \
	src/main.cpp \
	src/models.cpp \
	src/mini_json.cpp \
	src/direct_http_engine.cpp \
	src/http_client.cpp \
	src/local_http_bridge.cpp \
	src/api_client.cpp \
	src/storage.cpp \
	src/subtitle_parser.cpp \
	src/image_cache.cpp \
	src/media_player.cpp \
	src/ui_renderer.cpp \
	src/app.cpp

OBJS := $(patsubst src/%.cpp,build/%.o,$(SRCS))

CXXFLAGS := \
	--target=x86_64-pc-freebsd12-elf \
	-std=c++17 \
	-O2 \
	-fPIC \
	-funwind-tables \
	-fexceptions \
	-fcxx-exceptions \
	-D__PS4__ \
	-D__OPENORBIS__ \
	-D__ORBIS__ \
	-DPS4 \
	-D__BSD_VISIBLE \
	-D_BSD_SOURCE \
	-Wall \
	-Wno-unused-function \
	-Iinclude \
	-I$(OO_PS4_TOOLCHAIN)/include \
	-I$(OO_PS4_TOOLCHAIN)/include/c++/v1 \
	-I$(OO_PS4_TOOLCHAIN)/include/SDL2 \
	-I$(PORTLIBS)/include \
	-I$(PORTLIBS)/include/SDL2

LDFLAGS := \
	-m elf_x86_64 \
	-pie \
	--eh-frame-hdr \
	--wrap=clock_gettime \
	-T $(OO_PS4_TOOLCHAIN)/link.x \
	-L$(OO_PS4_TOOLCHAIN)/lib \
	-L$(PORTLIBS)/lib

LIBS := \
	--start-group \
	-lSDL2_ttf -lSDL2_image -lSDL2 \
	-lfreetype -lpng -ljpeg -lwebp \
	-lavformat -lavcodec -lswscale -lswresample -lavutil -lsamplerate \
	-lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lz \
	-lc++ -lc++abi -lunwind -lc -lm -lpthread \
	-lkernel -lSceLibcInternal -lSceSysmodule -lSceSystemService \
	-lSceSysUtil -lSceUserService -lScePad -lSceAudioOut \
	-lSceNet -lSceNetCtl -lScePigletv2VSH -lSceVideoOut \
	--end-group

.PHONY: all assets elf eboot pkg clean

all: pkg

build:
	@mkdir -p build

AUTH_INFO := 000000000000000000000000001C004000FF000000000080000000000000000000000000000000000000008000400040000000000000008000000000000000080040FFFF000000F000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000

assets:
	$(PYTHON) scripts/generate_assets.py --pkgtool $(PKG_TOOL)

build/%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(TARGET_ELF): $(OBJS)
	$(LD) $(LDFLAGS) $(OO_PS4_TOOLCHAIN)/lib/crt1.o $(OBJS) $(LIBS) -o $@

elf: $(TARGET_ELF)

$(TARGET_BIN): $(TARGET_ELF)
	@mkdir -p pkg
	$(CREATE_FSELF) -in=$(TARGET_ELF) --out=build/zonafilme.oelf --eboot=$(TARGET_BIN) --paid 0x3800000000000035 --authinfo $(AUTH_INFO)

eboot: $(TARGET_BIN)

pkg: assets $(TARGET_BIN)
	$(PYTHON) scripts/generate_assets.py --pkgtool $(PKG_TOOL)
	cd pkg && $(PKG_TOOL) pkg_build pkg.gp4 ..
	@if [ -f "$(CONTENT_ID).pkg" ]; then mv -f "$(CONTENT_ID).pkg" "$(TARGET_PKG)"; fi
	@echo "Built $(TARGET_PKG) successfully."

clean:
	rm -rf build pkg/eboot.bin $(TARGET_PKG) $(CONTENT_ID).pkg
