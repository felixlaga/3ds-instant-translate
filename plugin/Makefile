.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR      ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

CTRPFLIB    ?= $(DEVKITPRO)/libctrpf

TARGET      := 3DSTranslate
PLGINFO     := 3DSTranslate.plgInfo

BUILD       := Build
INCLUDES    := Includes
SOURCES     := Sources

#---------------------------------------------------------------------------------
# Code generation options for Nintendo 3DS ARM11 (MPCore, VFPv2 hard-float)
#---------------------------------------------------------------------------------
ARCH        := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
COMMON      := $(ARCH) -mword-relocations \
               -fomit-frame-pointer -ffunction-sections -fdata-sections -fno-strict-aliasing

TLS_FLAGS   :=
TLS_LIBS    := -lmbedtls -lmbedx509 -lmbedcrypto
ifeq ($(NO_TLS),1)
TLS_FLAGS   := -DTRANSLATE_NO_TLS
TLS_LIBS    :=
endif

CFLAGS      := $(COMMON) -O2 -std=gnu11 $(INCLUDE) -D__3DS__ $(TLS_FLAGS)
CXXFLAGS    := $(COMMON) -Os $(INCLUDE) -D__3DS__ $(TLS_FLAGS) -fno-rtti -fno-exceptions -std=gnu++17
ASFLAGS     := $(ARCH)
LDFLAGS     := -T $(TOPDIR)/3gx.ld $(ARCH) -Os -Wl,--gc-sections,--strip-discarded,--strip-debug

LIBS        := -lctrpf $(TLS_LIBS) -lctru
LIBDIRS     := $(CTRPFLIB) $(CTRULIB) $(PORTLIBS)

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT   := $(CURDIR)/$(TARGET)
export TOPDIR   := $(CURDIR)
export VPATH    := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR  := $(CURDIR)/$(BUILD)

CFILES          := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES        := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES          := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))

export LD       := $(CXX)
export OFILES   := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export INCLUDE  := $(foreach dir,$(INCLUDES),-I $(CURDIR)/$(dir)) \
                   $(foreach dir,$(LIBDIRS),-I $(dir)/include) \
                   -I $(CURDIR)/$(BUILD)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L $(dir)/lib)

.PHONY: $(BUILD) clean all re

all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

clean:
	@echo Cleaning $(TARGET)...
	@rm -fr $(BUILD) $(OUTPUT).3gx $(OUTPUT).elf

re: clean all

else

DEPENDS := $(OFILES:.o=.d)

$(OUTPUT).3gx : $(OFILES)

.PRECIOUS: %.elf
%.3gx: %.elf
	@echo Creating $(notdir $@)...
	@3gxtool -s $(word 1, $^) $(TOPDIR)/$(PLGINFO) $@

-include $(DEPENDS)

endif
