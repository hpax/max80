MAKEFLAGS = -R -r

prefix   := $(CURDIR)/gnu
bindir   := $(prefix)/bin

tooldir   = gnusrc
binutils  = $(tooldir)/binutils

all_config = --prefix=$(prefix) --disable-werror

z80_config = $(all_config) --target=z80-none-elf --with-python=no

all: gnu

pathify       = PATH='$(bindir):$(PATH)'
# -R -r fails, and one can't disable it, so strip all of MAKEFLAGS
# except any job-related options. Sigh.
gnu_makeflags = MAKEFLAGS=' $(filter -j% --job%,$(MAKEFLAGS))'
rsetup        = $(pathify) $(gnu_makeflags)
RMAKE	      = $(rsetup) $(MAKE)

clean:
	rm -rf *.build *~ *.bak \#* .\#* *.deps *.stamp

spotless: clean
	rm -rf gnu

.PHONY: gnu.src
gnu.src:
	if [ -f ../.gitmodules ] && \
	   git submodule status --recursive | grep -q '^[+-]'; then \
		git submodule update --init --recursive --recommend-shallow; \
		rm -rf gnu gnu.*.stamp ; \
	fi

.PHONY: gnu
gnu:
	$(MAKE) gnu.src
	$(MAKE) gnu.bin

.PHONY: gnu.bin
gnu.bin: gnu.z80.build.stamp

.PHONY: gnu.z80.build
gnu.z80.build: autotools
	mkdir -p $@
	cd $@ && $(rsetup) ../$(binutils)/configure $(z80_config)
	$(RMAKE) -C $@
	$(RMAKE) -C $@ install
	: >$@.stamp
