# Steam Link for Nintendo Switch (devkitPro / libnx)
# LAN build for Nintendo Switch.
# Usage:
#   make -j$(nproc)
#   make deploy IP=<switch-ip>      (nxlink upload)
#   make copy SD=/mnt/switch        (copy nro to SD card)

DEVKITPRO ?= /opt/devkitpro
DEVKITA64 := $(DEVKITPRO)/devkitA64
TOOLS     := $(DEVKITPRO)/tools/bin
PORTLIBS  := $(DEVKITPRO)/portlibs/switch
LIBNX     := $(DEVKITPRO)/libnx

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment, e.g. export DEVKITPRO=/opt/devkitpro")
endif

CC      := $(DEVKITA64)/bin/aarch64-none-elf-gcc
CXX     := $(DEVKITA64)/bin/aarch64-none-elf-g++
ELF2NRO := $(TOOLS)/elf2nro
NXLINK  := $(TOOLS)/nxlink
UAM     := $(TOOLS)/uam
NACPTOOL := $(TOOLS)/nacptool
PYTHON3 := python3

TARGET   := steam-link
APP_TITLE := Steam Link
VERSION  ?= 1.0.0
NACP_NAME    := Steam Link
NACP_AUTHOR  := most2820
NACP_VERSION := $(VERSION)
NACP_TITLEID := 0x0100534c4e4b1000
BUILD    := build
GEN      := $(BUILD)/gen
NRO      := $(TARGET).nro
ELF      := $(TARGET).elf

ARCH_FLAGS := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft \
              -ftls-model=local-exec -ffunction-sections -fdata-sections -fPIE

INCLUDES := -Isource -Isource/common -Isource/switch -I$(GEN) -I$(GEN)/i18n -I$(GEN)/hid \
            -Ithird_party -Ithird_party/ihslib/include -Ithird_party/ihslib/src \
            -Ithird_party/ihslib/src/client -Ithird_party/ihslib/src/protobuf -Ithird_party/ihslib/src/hid/sdl/include \
            -Ithird_party/jsmn \
            -isystem $(LIBNX)/include \
            -isystem $(PORTLIBS)/include \
            -isystem $(PORTLIBS)/include/SDL2 \
            -isystem $(PORTLIBS)/include/freetype2 \
            -isystem $(PORTLIBS)/include/libpng16 \
            -isystem $(PORTLIBS)/include/harfbuzz \
            -isystem $(PORTLIBS)/include/opus

DEFS := -D__SWITCH__ -DNSL_DIAGNOSTICS=0 -DNSL_GFX_DEKO=1 -DNSL_ADAPTIVE_PACING=1 \
        -DNSL_TEST_FORCE_1080=0 -DNSL_DEFAULT_DUALSENSE=0 -DIHSLIB_HID_SDL2=1 \
        -DIHSLIB_DIAGNOSTICS=0

COMMON_FLAGS := $(ARCH_FLAGS) -O2 -DNDEBUG -pthread $(DEFS)

CFLAGS   := $(COMMON_FLAGS) -std=gnu11 -D_GNU_SOURCE -Wno-unknown-pragmas $(INCLUDES) -MMD -MP
CXXFLAGS := $(COMMON_FLAGS) -std=c++17 -Wno-unknown-pragmas $(INCLUDES) -MMD -MP

LDFLAGS := $(ARCH_FLAGS) -specs=$(LIBNX)/switch.specs \
           -L$(PORTLIBS)/lib -L$(LIBNX)/lib -pthread -Wl,--gc-sections

LIBS := -Wl,--start-group \
        -lSDL2 -lSDL2_ttf \
        -lavformat -lavcodec -lswscale -lswresample -lavutil \
        -lopus -lmbedcrypto -lcurl -ljpeg \
        -lfreetype -lharfbuzz -lpng16 -lwebp -lz -lbz2 -ldav1d \
        -lEGL -lglapi -ldrm_nouveau \
        -ldeko3d -lnx -lpthread -lm \
        -Wl,--end-group

APP_C   := $(shell find source -name '*.c' | sort)
APP_CPP := source/common/host_addresses.cpp
IHS_C   := $(shell find third_party/ihslib/src -name '*.c' \
               ! -name 'impl_openssl.c' ! -name 'ihs_udp_sdl.c' ! -name 'ihs_thread_sdl.c' | sort)
PROTO_C := third_party/protobuf-c/protobuf-c.c
GEN_C   := $(GEN)/background.c $(GEN)/mainpanel_icons.c $(GEN)/quad_vert.c $(GEN)/quad_frag.c

C_SOURCES := $(APP_C) $(IHS_C) $(PROTO_C) $(GEN_C)

OBJECTS := $(patsubst %.c,$(BUILD)/obj/c/%.o,$(C_SOURCES)) \
           $(patsubst %.cpp,$(BUILD)/obj/cpp/%.o,$(APP_CPP))

GEN_I18N := $(GEN)/i18n/i18n_keys.h $(GEN)/i18n/i18n_data.h
GEN_HEADERS := $(GEN_I18N) $(GEN)/build_identity.h \
               $(GEN)/hid/ihslib/hid/sdl/config.h
APP_HEADERS := $(shell find source third_party/ihslib/include third_party/ihslib/src \
                    -name '*.h' | sort)

DEPS := $(OBJECTS:.o=.d)

.PHONY: all clean deploy copy FORCE

all: $(NRO)

$(BUILD)/obj/c/%.o: %.c $(GEN_HEADERS) $(APP_HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/cpp/%.o: %.cpp $(GEN_HEADERS) $(APP_HEADERS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

# --- generated sources / headers -------------------------------------------

$(GEN_I18N): resources/i18n/en.json resources/i18n/ru.json tools/compile-i18n.py
	@mkdir -p $(GEN)/i18n
	$(PYTHON3) tools/compile-i18n.py resources/i18n $(GEN)/i18n

$(GEN)/build_identity.h: FORCE
	@mkdir -p $(GEN)
	@printf '#pragma once\n#define NSL_APP_VERSION "$(VERSION)"\n#define NSL_SEMANTIC_VERSION "$(VERSION)"\n#define NSL_GIT_COMMIT "local"\n' > $@.tmp
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv $@.tmp $@

$(GEN)/hid/ihslib/hid/sdl/config.h: third_party/ihslib/src/hid/sdl/src/config.h.in
	@mkdir -p $(dir $@)
	printf '#pragma once\n#ifdef IHSLIB_HID_SDL2\n#include <SDL_version.h>\n#else\n#include <SDL3/SDL_version.h>\n#endif\n#define IHS_HID_SDL_TARGET_MAJOR 2\n#define IHS_HID_SDL_TARGET_MINOR 28\n#define IHS_HID_SDL_TARGET_PATCH 5\n' > $@

$(GEN)/control.nacp: FORCE
	@mkdir -p $(GEN)
	@$(NACPTOOL) --create "$(NACP_NAME)" "$(NACP_AUTHOR)" "$(NACP_VERSION)" $@.tmp --titleid=$(NACP_TITLEID)
	@$(PYTHON3) -c "d=bytearray(open('$@.tmp','rb').read()); d[0x3025]=0; open('$@.tmp','wb').write(bytes(d))"
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv $@.tmp $@

$(GEN)/background.c: resources/background.bmp tools/embed_asset.py
	@mkdir -p $(GEN)
	$(PYTHON3) tools/embed_asset.py $< $@ nsl_background

$(GEN)/mainpanel_icons.c: $(wildcard resources/mainpanel/*.rgba) tools/compile-mainpanel.py
	@mkdir -p $(GEN)
	$(PYTHON3) tools/compile-mainpanel.py resources/mainpanel $(GEN)

$(GEN)/quad_vert.dksh: source/switch/shaders/quad.vert $(UAM)
	@mkdir -p $(GEN)
	$(UAM) -s vert -o $@ $<

$(GEN)/quad_frag.dksh: source/switch/shaders/quad.frag $(UAM)
	@mkdir -p $(GEN)
	$(UAM) -s frag -o $@ $<

$(GEN)/quad_vert.c: $(GEN)/quad_vert.dksh tools/embed_asset.py
	$(PYTHON3) tools/embed_asset.py $< $@ nsl_quad_vert

$(GEN)/quad_frag.c: $(GEN)/quad_frag.dksh tools/embed_asset.py
	$(PYTHON3) tools/embed_asset.py $< $@ nsl_quad_frag

# --- link / package ----------------------------------------------------------

$(ELF): $(OBJECTS)
	$(CXX) $(LDFLAGS) $(OBJECTS) $(LIBS) -o $@

$(NRO): $(ELF) $(GEN)/control.nacp
	$(ELF2NRO) $< $@ --icon=resources/icon/icon.jpg --nacp=$(GEN)/control.nacp

# Upload the NRO over the network (start netloader in hbmenu first).
deploy: $(NRO)
ifndef IP
	$(error Usage: make deploy IP=<switch-ip>)
endif
	$(NXLINK) -s -a $(IP) $(NRO)

copy: $(NRO)
ifndef SD
	$(error Usage: make copy SD=/path/to/sd-card)
endif
	mkdir -p $(SD)/switch/$(TARGET)
	cp $(NRO) $(SD)/switch/$(TARGET)/

-include $(DEPS)

clean:
	rm -rf $(BUILD) $(ELF) $(NRO)