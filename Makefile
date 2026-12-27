MAKEFLAGS += -R -r

PROJECT   := max80
export PROJECT

SUBDIRS    = common $(llvm_build) myriscv/include myriscv/rtl \
	     tools roms/src esp32 rv32 fpga

ifeq ($(LLVM),)
llvm_build = myriscv/tools
llvm_dep   = $(llvm_build).all
else
export LLVM
endif

OPTDIRS    = sim
ALLDIRS    = $(SUBDIRS) $(OPTDIRS)
REVISIONS  = v1 v2 bypass

GIT_DIR   ?= .git
TEMP      ?= /tmp

MAX80_IP  ?= max80.local

CURL	   = curl
PERL	   = perl
PYTHON     = python
ESPTOOL   ?= esptool
export ESPTOOL

.SECONDEXPANSION:

all:

goals		:= all clean spotless prefpga myriscv

DIRS_all	 = $(SUBDIRS)
GOAL_all	 = all
DIRS_clean	 = $(ALLDIRS)
GOAL_clean	 = clean
DIRS_spotless	 = $(DIRS_clean)
GOAL_spotless	 = spotless
DIRS_prefpga	 = $(filter-out fpga,$(SUBDIRS))
GOAL_prefpga	 = all
DIRS_myriscv	 = $(filter myriscv/%,$(SUBDIRS))
GOAL_myriscv	 = all

.PHONY: $(goals)
$(goals) : local.$$(GOAL_$$@) $$(patsubst %,%.$$(GOAL_$$@),$$(DIRS_$$@))

.PHONY: $(ALLDIRS)
$(ALLDIRS) : $$@.all

.PHONY: $(foreach g,$(goals),%.$(g))
$(foreach g,$(goals),%.$(g)):
	[ '$*' = 'local' ] || $(MAKE) -C '$*' $(patsubst $*.%,%,$@)

.PHONY: $(REVISIONS)
$(REVISIONS): prefpga
	$(MAKE) -C fpga $@

common.all: | local.all

roms/src.all: | local.all tools.all

esp32.all: | local.all common.all

myriscv/rtl.all: | local.all $(llvm_dep) myriscv/include.all

tools.all: | local.all $(llvm_dep) myriscv/include.all

rv32.all: | local.all common.all tools.all roms/src.all

fpga.all: | local.all common.all tools.all rv32.all esp32.all myriscv/rtl.all

sim.all: | local.all common.all tools.all roms/src.all

.PHONY: local.all
local.all: src

.PHONY: src
src:
	if [ -f .gitmodules ]; then \
	if ! [ -f gitmodules.stamp ] || \
	git submodule status --recursive | grep -q '^[+-]'; then \
		git submodule sync --recursive ; \
		git submodule update --init --recursive --checkout \
			--force --recommend-shallow ; \
	: > gitmodules.stamp ; \
	fi ; \
	fi

local.clean:
	rm -f *~ ./\#* \# *.bak *.tmp stamp_*.bin config.txt status.txt
	rm -f config.txt status.txt version.h version.mk version.vh

local.spotless: local.clean
	$(MAKE) -C sim spotless
	rm -f gitmodules.stamp
	if [ -d .git ]; then rm -f common/version.mk; fi

# Obsolete target, need version
program flash:
	@echo 'Please specify one of: $(foreach rev,$(REVISIONS),$@-$(rev))' 1>&2
	@false

# FPGA-specific targets
program-% flash-%: prefpga
	$(MAKE) -C fpga $@

# ESP update by USB or serial port using esptool directly
upload-esp:
	$(MAKE) -C esp32 upload

ip = $(MAX80_IP)

# Generic upload for newer firmware (as opposed to specifying a version)
upload: upload-$(PROJECT)

# Reset generated but tracked files to keep them from bugging up
# git status etc.
resettable := \
	esp32/output/max80.ino.bin \
	fpga/max80.qpf \
	fpga/output/* \
	rv32/checksum.h

.PHONY: reset-gen
reset-gen:
	git reset $(resettable)

ifeq ($(PORT),)
# --- Upload via HTTP ---

upload-%:
	$(CURL) -v --data-binary @fpga/output/$*.fw 'http://$(ip)/sys/fwupdate'

# setver is not supported via HTTP
setver-%:
	@echo 'make $@ requires PORT= to be specified'
	@exit 1

# Configuration getting and setting
getconfig getstatus:
	$(CURL) -v --output config.txt 'http://$(ip)/sys/getconfig' && \
	$(CURL) -v --output status.txt 'http://$(ip)/sys/getstatus'

CONFIG = config.txt
setconfig: $(CONFIG)
	$(CURL) -v --data-binary '@$(CONFIG)' 'http://$(ip)/sys/setconfig'

else
# --- Upload via serial port/USB

FLASHMAX = $(PERL) ./tools/flashmax.pl --port '$(PORT)' $(FLASHOPT)

# Version-specific uploads for older firmware
upload-%:
	$(FLASHMAX) fpga/output/$*.fw

# Write board ID/revision to flash
setver-%:
	$(FLASHMAX) --setver 'MAX80 $*'

endif
