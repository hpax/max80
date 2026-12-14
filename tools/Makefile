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
	-g3 $(riscv_target_flags) \
	-Wno-unused-command-line-argument \
	-Wno-unknown-pragmas \
	-Wno-duplicate-decl-specifier \
	-Wno-unsequenced-volatile \
	-Wno-pointer-sign

riscv_config_opts = \
	CC_FOR_TARGET='$(llvmbin)/clang' \
	CXX_FOR_TARGET='$(llvmbin)/clang' \
	LD_FOR_TARGET='$(llvmbin)/ld.lld' \
	NM_FOR_TARGET='$(llvmbin)/llvm-nm' \
	AR_FOR_TARGET='$(llvmbin)/llvm-ar' \
	RANLIB_FOR_TARGET='$(llvmbin)/llvm-ranlib' \
	OBJCOPY_FOR_TARGET='$(llvmbin)/llvm-objcopy' \
	OBJDUMP_FOR_TARGET='$(llvmbin)/llvm-objdump' \
	READELF_FOR_TARGET='$(llvmbin)/llvm-readelf' \
	STRIP_FOR_TARGET='$(llvmbin)/llvm-strip' \
	CFLAGS_FOR_TARGET='$(newlib_target_flags)' \
	CXXFLAGS_FOR_TARGET='$(newlib_target_flags)'

newlib_config = $(all_config) \
	--target=$(riscv_tuple) $(riscv_config_opts) \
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
	--enable-newlib-retargetable-locking \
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
newlib.riscv.build.stamp: Makefile
newlib.riscv.build:
	mkdir -p $@
	cd $@ && $(rsetup) ../$(newlib)/configure $(newlib_config)
	$(RMAKE) -C $@
	$(RMAKE) -C $@ install
	: >$@.stamp

%.build.stamp:
	$(MAKE) $*.build
