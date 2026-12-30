MAKEFLAGS += Rr

include ../myriscv/tools/riscv-opts.mk

SUBDIRS  := gdb test roms fatfs/source zlib $(ROMDIRS)

LLVM	 ?= ../myriscv/tools/llvm/bin
CROSS	 := $(abspath $(LLVM))/
CC	  = $(CROSS)clang
LD	  = $(CROSS)ld.lld
OBJCOPY   = $(CROSS)llvm-objcopy
AR        = $(CROSS)llvm-ar
NM	  = $(CROSS)llvm-nm
SIZE	  = $(CROSS)llvm-size
PERL      = perl
GZIP	  = gzip

NEWLIB	  = ../tools/gnu/$(riscv_tuple)

common	 := ../common
romdir   := ../roms

INCLUDE   = -I. -I./include -I$(common) -I./zlib -I./fatfs/source \
	    -I$(NEWLIB)/include

CPPFLAGS  = -nostdlibinc $(INCLUDE) $(riscv_flags) -DON_FPGA
CFLAGS    = -g3 $(CPPFLAGS) -W -Wextra -D_GNU_SOURCE
SFLAGS    = $(CPPFLAGS)
LDFLAGS   = $(CFLAGS) \
	    --ld-path=$(LD) \
	    -L$(NEWLIB)/lib \
	    -Wl,-Map=$*.map \
	    -mrelax -Wl,--relax-gp \
		    -Wl,--gc-sections \
	    -Wl,--sort-section=alignment \
	    -Wl,-z,common-page-size=4 \
	    -Wl,-z,max-page-size=4

gendeps   = -MD -MF $(@D)/.$(@F).d -MT $@

# Delete output files on error
.DELETE_ON_ERROR:

# Don't delete intermediate files
.SECONDARY:

all: sram.bin dram.bin dram.hex checksum.h

genhdrs   = roms.h gdb/regstbl.h $(filter %.h,$(common_genfiles))
gensrcs   = ioregsa.S gdb/regstbl.c

include $(common)/rules.mk

.PHONY: check-boot check-newlib-lock check-gdbstub check-common-deps check-sdcard-dma check-esplink check-notifier check-netserv check-thread-stack check-decimal-format check-pun80
check-pun80:
	python3 test/pun80.py

.PHONY: check-decimal-format
check-decimal-format:
	$(MAKE) newlib_lock.o
	$(MAKE) -f test/boot.mk check-startup STARTUP_SRC=test/decimal-format.c \
		STARTUP_EXTRA_OBJS=newlib_lock.o STARTUP_LIBS=-lc \
		BUILD_DIR=/tmp/$(USER)/ai/max80-boot/decimal-format

check-thread-stack:
	$(MAKE) console.o newlib_lock.o
	$(MAKE) -f test/boot.mk check-startup STARTUP_SRC=test/thread-stack.c \
		STARTUP_EXTRA_OBJS='console.o newlib_lock.o' STARTUP_LIBS=-lc \
		BUILD_DIR=/tmp/$(USER)/ai/max80-boot/thread-stack

check-netserv:
	python3 test/netserv.py
	$(MAKE) check-esplink

check-notifier:
	$(MAKE) -f test/boot.mk check-startup STARTUP_SRC=test/notifier.c \
		BUILD_DIR=/tmp/$(USER)/ai/max80-boot/notifier

check-esplink: check-notifier
	python3 test/esplink.py
	$(MAKE) -f test/boot.mk check-startup STARTUP_SRC=test/esp-thread.c \
		BUILD_DIR=/tmp/$(USER)/ai/max80-boot/esp-thread
	$(MAKE) -f test/boot.mk check-startup STARTUP_SRC=test/esp-core.c \
		BUILD_DIR=/tmp/$(USER)/ai/max80-boot/esp-core
check-boot:
	$(MAKE) -f test/boot.mk check

check-newlib-lock:
	$(MAKE) -f test/boot.mk check-newlib-lock

.PHONY: check-filesystem
check-filesystem:
	python3 test/filesystem.py
	python3 test/timer.py
	$(MAKE) fatfs.o
	$(MAKE) -f test/boot.mk check-startup STARTUP_SRC=test/fatfs-mutex.c \
		STARTUP_EXTRA_OBJS=fatfs.o \
		BUILD_DIR=/tmp/$(USER)/ai/max80-boot/fatfs-mutex

.PHONY: check-rpc
check-rpc:
	python3 test/rpc.py

check-gdbstub:
	$(MAKE) -f test/boot.mk check-gdbstub

check-common-deps:
	python3 test/common-deps.py

check-sdcard-dma:
	$(MAKE) -f test/boot.mk check-sdcard-dma

LIBS    = max80.a roms.a fatfs.a zlib.a

ROMS     = $(shell find $(romdir) -name '*.rom' -print)
ROMOBJ   = $(patsubst $(romdir)/%.rom,roms/%.o,$(ROMS))

FORCEOBJ = crt0.o dummy.o die.o system.o killed.o ureg.o newlib_lock.o

COMMONSRC := $(patsubst $(common)/%,com/%,$(sort		\
			$(wildcard $(common)/*.c)		\
			$(filter %.c,$(common_genfiles))))
COMMONOBJ = $(COMMONSRC:.c=.o)

LIBOBJ   = ioregsa.o irqasm.o irqtable.o spurious_irq.o stacks.o \
	   sync_code.o \
	   console.o rtc.o romcopy.o spiflash.o esp.o \
	   config.o shutdown.o services.o \
	   sdcard.o fatfs.o rpc.o \
	   abcmem.o abcio.o abcdisk.o abcrtc.o abcpun80.o abcnetserv.o \
	   memset.o memcpy.o \
	   runtest.o start_test.o \
	   thread.o threadasm.o locks.o notifier.o \
	   timer.o \
	   ipaddr.o \
	   gdb/gdbstub.o gdb/gdbstub_entry.o gdb/io.o \
	   gdb/regs.o gdb/regstbl.o \
	   $(COMMONOBJ)

max80.a: $(LIBOBJ)
	rm -f $@
	$(AR) cq $@ $(LIBOBJ)

roms.a: $(ROMOBJ)
	rm -f $@.tmp
	$(AR) cq $@.tmp $(ROMOBJ)
	if cmp -s $@ $@.tmp; then rm -f $@.tmp; \
	else mv -f $@.tmp $@; fi

FATFS_C = $(wildcard fatfs/source/*.c)
FATFS_O = $(FATFS_C:.c=.o)
fatfs.a: $(FATFS_O)
	rm -f $@
	$(AR) cq $@ $(FATFS_O)

ZLIB_C = $(wildcard zlib/*.c)
ZLIB_O = $(ZLIB_C:.c=.o)
zlib.a: $(ZLIB_O)
	rm -f $@
	$(AR) cq $@ $(ZLIB_O)

CFLAGS_zlib/inflate.c := -Wno-implicit-fallthrough
CFLAGS_zlib/infback.c := -Wno-implicit-fallthrough

CFLAGS_memset.c := -O2

%.hex: %.elf
	$(OBJCOPY) -O ihex $< $@

%.mem: %.bin
	$(BIN2MEM) $< > $@

sram.bin: max80.elf
	$(OBJCOPY) -O binary -R '.dram*' $< $@

dram.bin: max80.elf
	$(OBJCOPY) -O binary -j '.dram*' $< $@

%.bin: %.elf
	$(OBJCOPY) -O binary $< $@

%.gz: %
	$(GZIP) -9 < $< > $@

checksum.h: dram.bin sram.bin checksum.pl
	$(PERL) checksum.pl -o $@ -p sram.bin \
		-l $$($(NM) -n max80.elf --radix=d | \
			grep ' [A-Z] __dram_init_len$$' | \
			awk '{ print $$1; }') \
		dram.bin

testimg.bin: testimg.elf
	$(OBJCOPY) -O binary $< $@

testimg.o: testimg.S testimg.bin

%.hex: %.bin
	$(OBJCOPY) -I binary -O ihex $< $@

# Objects specific to certain executables
max80.elf: diskcache.o

jtagupd.elf: sbrk.o

%.elf: %.ild $(FORCEOBJ) %.o $(LIBS) $(NEWLIB)/lib/libc.a
	$(CC) $(LDFLAGS) -Wl,-T,$< -o $@ \
		-Wl,--start-group $(filter-out $< crt0.o,$^) -Wl,--end-group

%.o: %.c $(genhdrs)
	$(CC) $(CFLAGS) $(CFLAGS_$<) $(gendeps) -c -o $@ $<

%.s: %.c $(genhdrs)
	$(CC) $(CFLAGS) $(CFLAGS_$<) $(gendeps) -S -o $@ $<

%.i: %.c $(genhdrs)
	$(CC) $(CFLAGS) $(CFLAGS_$<) $(gendeps) -E -o $@ $<

%.o: %.S $(genhdrs)
	$(CC) $(SFLAGS) $(SFLAGS_$<) $(gendeps) -c -o $@ $<

%.s: %.S $(genhdrs)
	$(CC) $(SFLAGS) $(SFLAGS_$<) $(gendeps) -E -o $@ $<

com:
	mkdir -p $@

$(COMMONSRC) : com/% : $(common)/% | com
	cp -f $< $@

ioregsa.S: ioregs.h ioregsa.pl $(genhdrs)
	$(PERL) ioregsa.pl $< $@

romname = $(subst /,_,$(patsubst src/%,%,$(patsubst roms/%,%,$(1:.o=))))

roms/%.o: $(romdir)/%.rom rom.S
	mkdir -p $(@D)
	$(CC) $(SFLAGS) $(SFLAGS_$(F<)) \
		-DNAME=$(call romname,$@) \
		-DFILE='"$<"' -c -o $@ rom.S

roms.h: romlist.pl $(ROMOBJ)
	$(SIZE) -B $(ROMOBJ) | \
		$(PERL) '$<' roms/src roms > $@.tmp && \
		$(call replace_if_changed,$@)
abcmem.o: roms.h

%.ild: %.ld $(genhdrs)
	$(CC) $(CFLAGS) $(CFLAGS_$<) $(gendeps) \
		-x assembler-with-cpp \
		-fdollars-in-identifiers \
		-C -P -E $< | $(PERL) -pe 's:^(#.*)$$:/* $$1 */:' > $@

gdb/regstbl.c gdb/regstbl.h gdb/regstbl.xml &: gdb/regstbl.pl
	$(PERL) $< gdb/regstbl.c gdb/regstbl.h gdb/regstbl.xml

clean:
	for d in . $(shell find $(SUBDIRS) -type d); do \
		rm -f $$d/*.a $$d/*.o $$d/*.i $$d/*.s $$d/*.elf $$d/*.bin \
		$$d/.*.d $$d/*.ild $$d/*.map $$d/*.lst; \
	done
	rm -rf roms com
	rm -f $(filter-out $(common)/%,$(genhdrs) $(gensrcs))

spotless: clean
	rm -f *.mem *.hex *.mif checksum.h

-include $(patsubst %,%/.*.d,. com $(SUBDIRS))
