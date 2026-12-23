#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------
# InputTest-Pro Companion Overlay (.ovl via libtesla)
# Uso: coloque libtesla em overlay/lib/libtesla ou passe LIBTESLA_DIR=/caminho/libtesla
#---------------------------------------------------------------------------------

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif

TOPDIR ?= .
include $(DEVKITPRO)/libnx/switch_rules

LIBTESLA_DIR ?= lib/libtesla

TARGET		:=	InputTest-Pro
BUILD		:=	build
SOURCES		:=	source
INCLUDES	:=	../source
TESLA_INC	:=	$(if $(filter /%,$(LIBTESLA_DIR)),$(LIBTESLA_DIR)/include,$(CURDIR)/$(LIBTESLA_DIR)/include)

APP_TITLE	:=	InputTest-Pro Overlay
APP_AUTHOR	:=	InputTest-Pro Dev
APP_VERSION	:=	1.0.0
NO_ICON		:=	1

ARCH		:=	-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE

CFLAGS		:=	-g -Wall -Wno-unused-parameter -O2 -ffunction-sections -fdata-sections \
				$(ARCH) $(DEFINES) $(INCLUDE) -D__SWITCH__

CXXFLAGS	:=	$(CFLAGS) -std=gnu++20 -fno-exceptions

ASFLAGS		:=	-g $(ARCH)
LDFLAGS		:=	-specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,--gc-sections -Wl,-Map,$(notdir $*.map)

LIBS		:=	-lnx
LIBDIRS		:=	$(PORTLIBS) $(LIBNX)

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
export INCLUDE	:=	-I"$(TESLA_INC)" \
					$(foreach dir,$(INCLUDES),-I"$(CURDIR)/$(dir)") \
					$(foreach dir,$(LIBDIRS),-I"$(dir)/include") \
					-I"$(CURDIR)/$(BUILD)"

export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L"$(dir)/lib")

export NROFLAGS	:=	--nacp="../$(TARGET).nacp"

.PHONY: $(BUILD) clean all

all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f ../Makefile IN_BUILD_DIR=1

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).ovl $(TARGET).nro $(TARGET).nacp $(TARGET).elf

else

.PHONY: all

DEPENDS	:=	$(OFILES:.o=.d)

all: $(OUTPUT).ovl

$(OUTPUT).ovl: $(OUTPUT).elf $(OUTPUT).nacp
	@elf2nro $< $@ $(NROFLAGS)
	@echo built ... $(notdir $@)

$(OUTPUT).elf: $(OFILES)

-include $(DEPENDS)

endif
