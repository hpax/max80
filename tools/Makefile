MAKEFLAGS = -R -r

include ../myriscv/tools/riscv-opts.mk

prefix   := $(CURDIR)/gnu
bindir   := $(prefix)/bin
llvmbin	 := $(abspath $(CURDIR)/../myriscv/tools/llvm/bin)

tooldir   = gnusrc
binutils  = $(tooldir)/binutils
newlib    = $(tooldir)/newlib

all_config = --disable-option-checking \
		--prefix=$(prefix) \
		--disable-werror \
		--with-system-zlib

z80_config = $(all_config) --target=z80-none-elf --with-python=no

newlib_target_flags = \
	$(riscv_target_flags) \
	-Wno-unused-command-line-argument \
	-Wno-unknown-pragmas \
	-Wno-duplicate-decl-specifier \
	-Wno-unsequenced-volatile \
	-Wno-pointer-sign \
	-D__SCHAR_WIDTH__=__CHAR_BIT__ \
	-D__LONG_LONG_WIDTH__=__LLONG_WIDTH__

riscv_config_opts := \
	CC_FOR_TARGET=clang \
	CXX_FOR_TARGET=clang \
	LD_FOR_TARGET=ld.lld \
	NM_FOR_TARGET=llvm-nm \
	AR_FOR_TARGET=llvm-ar \
	RANLIB_FOR_TARGET=llvm-ranlib \
	OBJCOPY_FOR_TARGET=llvm-objcopy \
	OBJDUMP_FOR_TARGET=llvm-objdump \
	READELF_FOR_TARGET=llvm-readelf \
	STRIP_FOR_TARGET=llvm-strip \
	CFLAGS_FOR_TARGET='$(newlib_target_flags)' \
	CXXFLAGS_FOR_TARGET='$(newlib_target_flags)'

gnu_riscv_tuple = riscv32-myriscv-elf

newlib_config = $(all_config) \
	--target=$(gnu_riscv_tuple) $(riscv_config_opts) \
	--with-build-time-tools='$(llvmbin)' \
	--disable-libquadmath \
	--disable-libstdcxx \
	--disable-libada \
	--disable-libssp \
	--disable-host-shared \
	--disable-multilib \
	--disable-newlib-register-fini \
	--enable-newlib-io-long-long \
	--disable-newlib-mb \
	--disable-newlib-atexit-dynamic-alloc \
	--enable-newlib-reent-thread-local \
	--enable-lite-exit \
	--enable-newlib-use-gdtoa \
	--enable-newlib-hw-misaligned-acess \
	--enable-newlib-multithread \
	--disable-newlib-io-float \
	--disable-newlib-supplied-syscalls

all: gnu

pathify       = PATH='$(bindir):$(llvmbin):$(PATH)'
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
		rm -rf gnu *.build *.stamp ; \
	fi

.PHONY: gnu
gnu:
	$(MAKE) gnu.src
	$(MAKE) gnu.bin

.PHONY: gnu.bin
gnu.bin: binutils.z80.build.stamp newlib.riscv.build.stamp

.PHONY: binutils.z80.build
binutils.z80.build:
	mkdir -p $@
	cd $@ && $(rsetup) ../$(binutils)/configure $(z80_config)
	$(RMAKE) -C $@
	$(RMAKE) -C $@ install
	: >$@.stamp

.PHONY: newlib.riscv.build
newlib.riscv.build:
	mkdir -p $@
	cd $@ && $(rsetup) ../$(newlib)/configure $(newlib_config)
	$(RMAKE) -C $@
	$(RMAKE) -C $@ install
	: >$@.stamp

%.build.stamp:
	$(MAKE) $*.build
