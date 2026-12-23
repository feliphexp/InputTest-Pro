#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------
# InputTest-Pro Makefile (Nintendo Switch .nro via devkitPro / devkitA64 / libnx)
# Nota: O Switch utiliza arquitetura AArch64 (devkitA64 + switch_rules sob DEVKITPRO),
# diferente de consoles ARM 32-bit (DEVKITARM).
#---------------------------------------------------------------------------------

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif

TOPDIR ?= .
include $(DEVKITPRO)/libnx/switch_rules

#---------------------------------------------------------------------------------
# Metadata for Switch Homebrew (.nro / .nacp)
#---------------------------------------------------------------------------------
TARGET		:=	InputTest-Pro
BUILD		:=	build
SOURCES		:=	source
INCLUDES	:=	source

APP_TITLE	:=	InputTest-Pro
APP_AUTHOR	:=	InputTest-Pro Dev
APP_VERSION	:=	1.0.0

#---------------------------------------------------------------------------------
# Compiler & Linker Flags
#---------------------------------------------------------------------------------
ARCH		:=	-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE

CFLAGS		:=	-g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -O2 -ffunction-sections -fdata-sections \
				$(ARCH) $(DEFINES) \
				$(INCLUDE) \
				-I$(PORTLIBS)/include \
				-I$(PORTLIBS)/include/SDL2 \
				-D__SWITCH__

CXXFLAGS	:=	$(CFLAGS) -std=gnu++17 -fno-rtti -fno-exceptions

ASFLAGS		:=	-g $(ARCH)
LDFLAGS		:=	-specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,--gc-sections -Wl,-Map,$(notdir $*.map)

LIBS		:=	-lSDL2_ttf -lSDL2 \
				-lharfbuzz -lfreetype -lpng16 -lbz2 -lz \
				-lEGL -lglapi -ldrm_nouveau \
				-lpthread -lm -lnx

LIBDIRS		:=	$(PORTLIBS) $(LIBNX)

#---------------------------------------------------------------------------------
# Build boilerplate
#---------------------------------------------------------------------------------
ifneq ($(IN_BUILD_DIR),1)

export OUTPUT	:=	../$(TARGET)
export TOPDIR	:=	..

export VPATH	:=	$(foreach dir,$(SOURCES),../$(dir))

export DEPSDIR	:=	.

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))

export LD		:=	$(CXX)
export OFILES	:=	$(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I"$(CURDIR)/$(dir)") \
					$(foreach dir,$(LIBDIRS),-I"$(dir)/include") \
					-I"$(CURDIR)/$(BUILD)"

export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L"$(dir)/lib")

export NROFLAGS	:=	--nacp="../$(TARGET).nacp"

HOST_CXX	?=	g++

.PHONY: $(BUILD) clean all test-host

all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f ../Makefile IN_BUILD_DIR=1

test-host:
	$(HOST_CXX) -std=c++17 -Wall -Wextra -O2 -Isource \
		tests/test_telemetry.cpp source/telemetry.cpp source/profile_exporter.cpp source/rumble_test.cpp \
		-o build_host_tests
	./build_host_tests

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).nro $(TARGET).nacp $(TARGET).elf build_host_tests build_host_tests.exe

else

.PHONY: all

DEPENDS	:=	$(OFILES:.o=.d)

all: $(OUTPUT).nro

$(OUTPUT).nro: $(OUTPUT).elf $(OUTPUT).nacp
	@elf2nro $< $@ $(NROFLAGS)
	@echo built ... $(notdir $@)

$(OUTPUT).elf: $(OFILES)

-include $(DEPENDS)

endif
