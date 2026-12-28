#---------------------------------------------------------------------------------
# Clear the implicit built in rules
#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>devkitPro")
endif

ifeq ($(strip $(DEVKITPPC)),)
$(error "Please set DEVKITPPC in your environment. export DEVKITPPC=<path to>devkitPPC")
endif

include $(DEVKITPRO)/libogc2/gamecube_rules

#---------------------------------------------------------------------------------
# TARGET is the name of the output
# BUILD is the directory where object files & intermediate files will be placed
# SOURCES is a list of directories containing source code
# INCLUDES is a list of directories containing extra header files
#---------------------------------------------------------------------------------
TARGET		:=	KunaiLoader
BUILD		:=	build
SOURCES		:=	source source/fatfs source/etc source/kunaigc source/lfs source/packages
DATA		:=	data
INCLUDES	:=

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------

CFLAGS		= -g -Os -Wall -ffunction-sections -fdata-sections \
		-fno-asynchronous-unwind-tables -fno-unwind-tables $(MACHDEP) $(INCLUDE) -flto
CXXFLAGS	= $(CFLAGS)

LDFLAGS		= -g $(MACHDEP) -Wl,--gc-sections,-Map,$(notdir $@).map -T$(DEPSDIR)/../ipl.ld

#---------------------------------------------------------------------------------
# any extra libraries we wish to link with the project
#---------------------------------------------------------------------------------
LIBS	:=	-ljansson -lsodium -lxxhash -lz -lbba -logc -lm

#---------------------------------------------------------------------------------
# list of directories containing libraries, this must be the top level containing
# include and lib
#---------------------------------------------------------------------------------
LIBDIRS	:= $(PORTLIBS)

#---------------------------------------------------------------------------------
# no real need to edit anything past this point unless you need to add additional
# rules for different file extensions
#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT		:=	$(CURDIR)/$(BUILD)/$(TARGET)
export OUTPUT_SX	:=	$(CURDIR)/$(BUILD)/qoob_sx_$(TARGET)_upgrade

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
			$(foreach dir,$(DATA),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(CURDIR)/$(BUILD)

#---------------------------------------------------------------------------------
# automatically build a list of object files for our project
#---------------------------------------------------------------------------------
CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
sFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
SFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.S)))
BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

#---------------------------------------------------------------------------------
# use CXX for linking C++ projects, CC for standard C
#---------------------------------------------------------------------------------
ifeq ($(strip $(CPPFILES)),)
	export LD	:=	$(CC)
else
	export LD	:=	$(CXX)
endif

export OFILES_BIN	:=	$(addsuffix .o,$(BINFILES))
export OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(sFILES:.s=.o) $(SFILES:.S=.o)
export OFILES := $(OFILES_BIN) $(OFILES_SOURCES)

export HFILES := $(addsuffix .h,$(subst .,_,$(BINFILES)))

#---------------------------------------------------------------------------------
# build a list of include paths
#---------------------------------------------------------------------------------
export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
			$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
			-I$(CURDIR)/$(BUILD) \
			-I$(LIBOGC_INC)

#---------------------------------------------------------------------------------
# build a list of library paths
#---------------------------------------------------------------------------------
export LIBPATHS	:=	-L$(LIBOGC_LIB) $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

#---------------------------------------------------------------------------------
# build tools
#---------------------------------------------------------------------------------
export BUILDTOOLS	:=	$(CURDIR)/buildtools
export DOL2IPL		:=	$(BUILDTOOLS)/dol2ipl.py
ifeq ($(OS),Windows_NT)
export DOL2GCI		:=	$(BUILDTOOLS)/dol2gci.exe
export DOLTOOL		:=	$(BUILDTOOLS)/doltool.exe
else
export DOL2GCI		:=	$(BUILDTOOLS)/dol2gci
export DOLTOOL		:=	$(BUILDTOOLS)/doltool
endif

#---------------------------------------------------------------------------------

.PHONY: all dol gci qoobpro qoobsx viper $(BUILD) clean run

export BUILD_MAKE := +@mkdir -p $(BUILD) && $(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

#---------------------------------------------------------------------------------
all: dol

.PHONY: test
test: dol
	@python3 tests/image.py $(DEVKITPPC)/bin/powerpc-eabi-nm
	@cc -std=gnu11 -Wall -Wextra -Werror -idirafter $(LIBOGC_INC) tests/storage.c source/etc/dol.c source/etc/ffshim.c source/fatfs/ff.c source/fatfs/ffunicode.c -Wno-unused-function -o $(BUILD)/test-storage
	@$(BUILD)/test-storage
	@cc -std=gnu11 -Wall -Wextra -Werror -Itests/mock -idirafter $(LIBOGC_INC) tests/gecko.c source/etc/dol.c -o $(BUILD)/test-gecko
	@$(BUILD)/test-gecko
	@cc -std=gnu11 -Wall -Wextra -Werror -Itests/mock -idirafter $(LIBOGC_INC) tests/netmon.c -o $(BUILD)/test-netmon
	@$(BUILD)/test-netmon
	@cc -std=gnu11 -Wall -Wextra -Werror -Itests/mock -idirafter $(LIBOGC_INC) tests/detect.c -o $(BUILD)/test-detect
	@$(BUILD)/test-detect
	@cc -std=gnu11 -Wall -Wextra -Werror -idirafter $(LIBOGC_INC) \
        -idirafter $(DEVKITPRO)/portlibs/ppc/include -DXXH_INLINE_ALL -DXXH_VECTOR=XXH_SCALAR tests/system.c \
        source/etc/system_data.c source/etc/dol.c -l:libz.so.1 -o $(BUILD)/test-system
	@$(BUILD)/test-system
	@cd $(BUILD) && cc -std=gnu11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
        -Wl,--gc-sections -idirafter $(LIBOGC_INC) -idirafter $(DEVKITPRO)/portlibs/ppc/include \
        -DXXH_INLINE_ALL -DXXH_VECTOR=XXH_SCALAR ../tests/system_ui.c ../source/etc/system_data.c ../source/etc/dol.c ../source/cube.c ../source/art.S \
        -l:libz.so.1 -l:libcrypto.so.3 -lm -o test-system-ui
	@$(BUILD)/test-system-ui
	@cd $(BUILD) && cc -std=gnu11 -Wall -Wextra -Werror $(TEST_FLAGS) -I../tests/mock \
        -idirafter $(DEVKITPRO)/portlibs/ppc/include ../tests/ui.c ../source/cube.c ../source/art.S -l:libz.so.1 -lm -o test-ui
	@$(BUILD)/test-ui
	@cd $(BUILD) && cc -std=gnu11 -Wall -Wextra -Werror $(TEST_FLAGS) -I../tests/mock \
        -ffunction-sections -fdata-sections -Wl,--gc-sections -idirafter $(LIBOGC_INC) \
        -idirafter $(DEVKITPRO)/portlibs/ppc/include ../tests/browser.c ../source/cube.c ../source/art.S -l:libz.so.1 -lm -o test-browser
	@$(BUILD)/test-browser
	@cc -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -Itests/mock -idirafter $(LIBOGC_INC) \
        -ffunction-sections -fdata-sections -Wl,--gc-sections tests/flash.c source/etc/internal.c \
        source/etc/ffshim.c source/etc/dol.c source/packages/flash.c source/lfs/lfs.c source/lfs/lfs_util.c -o $(BUILD)/test-flash
	@$(BUILD)/test-flash
	@cc -std=gnu11 -Wall -Wextra -Werror -Itests/mock -idirafter $(LIBOGC_INC) tests/flash_io.c source/lfs/lfs.c source/lfs/lfs_util.c -o $(BUILD)/test-flash-io
	@$(BUILD)/test-flash-io

.PHONY: test-packages
test-packages:
	@mkdir -p $(BUILD)
	@cc -std=gnu11 -Wall -Wextra -Werror -idirafter $(DEVKITPRO)/portlibs/ppc/include tests/packages.c source/packages/catalog.c source/etc/dol.c source/packages/http.c -l:libjansson.so.4 -l:libsodium.so.23 -o $(BUILD)/test-packages
	@python3 tests/packages.py

.PHONY: test-depot
test-depot:
	@mkdir -p $(BUILD)
	@cc -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function $(TEST_FLAGS) \
	    -idirafter $(LIBOGC_INC) -idirafter $(DEVKITPRO)/portlibs/ppc/include \
	    tests/depot.c source/packages/depot.c source/packages/catalog.c source/etc/dol.c source/packages/http.c \
	    source/etc/ffshim.c source/fatfs/ff.c source/fatfs/ffunicode.c \
	    -l:libjansson.so.4 -l:libsodium.so.23 -l:libz.so.1 -o $(BUILD)/test-depot
	@$(BUILD)/test-depot

dol:
	$(BUILD_MAKE) $(OUTPUT).dol
gci:
	$(BUILD_MAKE) $(OUTPUT).gci
qoobpro:
	$(BUILD_MAKE) $(OUTPUT).gcb
qoobsx:
	$(BUILD_MAKE) $(OUTPUT_SX).elf
viper:
	$(BUILD_MAKE) $(OUTPUT).vgc

#---------------------------------------------------------------------------------
$(BUILD): all

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -rf $(BUILD)

#---------------------------------------------------------------------------------
run: $(BUILD)
	usb-load $(OUTPUT).dol

#---------------------------------------------------------------------------------
else

DEPENDS	:=	$(OFILES:.o=.d)

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------

#---------------------------------------------------------------------------------
# Base DOL
#---------------------------------------------------------------------------------
$(OUTPUT).raw.dol: $(OUTPUT).elf
	@elf2dol $< $@
$(OUTPUT).flash.dol: unpack.bin $(OUTPUT).raw.dol $(DEPSDIR)/../tools/pack.py
	@echo pack ... $(notdir $@)
	@python3 $(DEPSDIR)/../tools/pack.py unpack.bin $(OUTPUT).raw.dol $@
$(OUTPUT).dol: $(OUTPUT).flash.dol $(DEPSDIR)/../tools/flash_image.py
	@python3 $(DEPSDIR)/../tools/flash_image.py $< $@
$(OUTPUT).elf: $(OFILES)

# The unpacker runs before the loader, without libogc2 or floating point.
UNPACKER := $(DEPSDIR)/../unpacker
unpack.bin: $(wildcard $(UNPACKER)/*.* $(UNPACKER)/xz/*) $(DEPSDIR)/../Makefile
	@echo unpacker ... $(notdir $@)
	@$(CC) $(MACHDEP) -msoft-float -O2 -Wall -G0 -ffreestanding -fno-tree-loop-distribute-patterns \
		-fno-asynchronous-unwind-tables -nostdlib -Wl,--gc-sections,--build-id=none,-z,noexecstack \
		-T $(UNPACKER)/link.ld $(UNPACKER)/start.S $(UNPACKER)/unpack.c -o unpack.elf
	@$(OBJCOPY) -O binary -j .text unpack.elf $@

$(OFILES): $(DEPSDIR)/../ipl.ld $(DEPSDIR)/../Makefile

$(OFILES_SOURCES) : $(HFILES)
art.o: $(DEPSDIR)/../assets/gui.bin $(DEPSDIR)/../assets/cube.bin
browser.o: $(wildcard $(DEPSDIR)/../.catalog/catalog.h)

#---------------------------------------------------------------------------------
# GCI
#---------------------------------------------------------------------------------
%.gci: %.dol
	@echo convert DOL to GCI ... $(notdir $@) $(DOL2GCI)
	@$(DOL2GCI) $< $@ boot.dol

#---------------------------------------------------------------------------------
# Qoob Pro
#---------------------------------------------------------------------------------
$(OUTPUT).gcb: $(OUTPUT).flash.dol
	@echo pack Qoob Pro IPL ... $(notdir $@)
	@cd $(PWD); $(DOL2IPL) ipl.rom $< $@

#---------------------------------------------------------------------------------
# Qoob SX
#---------------------------------------------------------------------------------
$(OUTPUT).qbsx: $(OUTPUT).flash.elf
	@echo pack Qoob SX IPL ... $(notdir $@)
	@cd $(PWD); $(DOL2IPL) /dev/null $< $@

$(OUTPUT_SX).elf: $(OUTPUT).qbsx
	@echo splice Qoob SX updater ... $(notdir $@)
	@cd $(PWD); cp -f qoob_sx_13c_upgrade.elf $@
	@cd $(PWD); dd if=$< of=$@ obs=4 seek=1851 conv=notrunc
	@cd $(PWD); printf 'QOOB SX iplboot install\0' \
		| dd of=$@ obs=4 seek=1810 conv=notrunc

#---------------------------------------------------------------------------------
# Viper
#---------------------------------------------------------------------------------
$(OUTPUT).vgc: $(OUTPUT).flash.dol
	@echo pack Viper IPL... $(notdir $@)
	@cd $(PWD); $(DOL2IPL) /dev/null $< $@

$(OUTPUT).flash.elf: $(OUTPUT).flash.dol
	@echo convert packed DOL to ELF ... $(notdir $@)
	@$(DOLTOOL) -e $<

-include $(DEPENDS)

#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------
