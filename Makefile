MAKEFLAGS += -R -r

PROJECT   := max80
SUBDIRS   := common myriscv/tools myriscv/include myriscv/rtl \
	     tools roms/asmsrc esp32 rv32 fpga
OPTDIRS   := sim
ALLDIRS   := $(SUBDIRS) $(OPTDIRS)
REVISIONS := v1 v2 bypass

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

DIRS_all	:= $(SUBDIRS)
GOAL_all	:= all
DIRS_clean	:= $(ALLDIRS)
GOAL_clean	:= clean
DIRS_spotless	:= $(DIRS_clean)
GOAL_spotless	:= spotless
DIRS_prefpga	:= $(filter-out fpga,$(SUBDIRS))
GOAL_prefpga	:= all
DIRS_myriscv	:= $(filter myriscv/%,$(SUBDIRS))
GOAL_myriscv	:= all

.PHONY: $(goals)
$(goals) : local.$$(GOAL_$$@) $$(patsubst %,%.$$(GOAL_$$@),$$(DIRS_$$@))

.PHONY: $(ALLDIRS)
$(ALLDIRS) : $$@.all

.PHONY: $(foreach g,$(goals),%.$(g))
$(foreach g,$(goals),%.$(g)):
	$(MAKE) -C '$*' $(patsubst $*.%,%,$@)

.PHONY: $(REVISIONS)
$(REVISIONS): prefpga
	$(MAKE) -C fpga $@

.PHONY: version.mk
version.mk:
	if git log -n 1 --date=iso --pretty="format:\
PROJECT=$(PROJECT)%n\
COMMIT_VERSION=%(describe:abbrev=6)%n\
COMMIT_ID=%H%nCOMMIT_MAGIC=%h%n\
COMMIT_DATE=%ci%n\
COMMIT_AUTHOR=%an <%ae>%n\
" > '$@.tmp' 2>/dev/null && \
	! cmp -s '$@' '$@.tmp' 2>/dev/null; then \
	mv -f '$@.tmp' '$@'; else rm -f '$@.tmp'; fi

version.%: version.mk version.%.sed
	sed -f $@.sed $< > $@

.PHONY: version
version: version.mk version.h version.vh

$(SUBDIRS:%=%.all): version.mk

esp32.all: version.h | common.all

myriscv/rtl.all: | myriscv/include.all myriscv/tools.all

tools.all: | myriscv/tools.all myriscv/include.all

rv32.all: version.h | common.all tools.all roms/asmsrc.all

fpga.all: version.vh | common.all tools.all rv32.all esp32.all myriscv/rtl.all

sim.all: | common.all tools.all roms/asmsrc.all

local.all:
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

local.spotless: local.clean
	$(MAKE) -C sim spotless
	rm -f version.h version.vh gitmodules.stamp
	if [ -d .git ]; then rm -f version.mk; fi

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
