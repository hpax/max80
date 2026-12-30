/* -*- ld-script -*-
 *
 * Linker script for MAX80 firmware
 */

#define __LDSCRIPT__
#include "sys.h"
#include "iodevs.h"
#include "iodeva.h"

OUTPUT_FORMAT("elf32-littleriscv", "elf32-littleriscv",
              "elf32-littleriscv")
OUTPUT_ARCH(riscv)
ENTRY(___reset)
EXTERN(_NULL)
EXTERN(_reset)
EXTERN(_irq)
EXTERN(IODEV_BASE)

MEMORY
{
	SRAM	: org = SRAM_ADDR,  len = SRAM_SIZE
	DRAM	: org = SDRAM_ADDR, len = SDRAM_SIZE
}

SECTIONS
{
	/* Debugging sections */
  /* Stabs debugging sections.  */
  .stab          0 : { *(.stab) }
  .stabstr       0 : { *(.stabstr) }
  .stab.excl     0 : { *(.stab.excl) }
  .stab.exclstr  0 : { *(.stab.exclstr) }
  .stab.index    0 : { *(.stab.index) }
  .stab.indexstr 0 : { *(.stab.indexstr) }
  .comment       0 : { *(.comment) }
  .gnu.build.attributes : { *(.gnu.build.attributes .gnu.build.attributes.*) }
  /* DWARF debug sections.
     Symbols in the DWARF debugging sections are relative to the beginning
     of the section so we begin them at 0.  */
  /* DWARF 1.  */
  .debug          0 : { *(.debug) }
  .line           0 : { *(.line) }
  /* GNU DWARF 1 extensions.  */
  .debug_srcinfo  0 : { *(.debug_srcinfo) }
  .debug_sfnames  0 : { *(.debug_sfnames) }
  /* DWARF 1.1 and DWARF 2.  */
  .debug_aranges  0 : { *(.debug_aranges) }
  .debug_pubnames 0 : { *(.debug_pubnames) }
  /* DWARF 2.  */
  .debug_info     0 : { *(.debug_info .gnu.linkonce.wi.*) }
  .debug_abbrev   0 : { *(.debug_abbrev) }
  .debug_line     0 : { *(.debug_line .debug_line.* .debug_line_end) }
  .debug_frame    0 : { *(.debug_frame) }
  .debug_str      0 : { *(.debug_str) }
  .debug_loc      0 : { *(.debug_loc) }
  .debug_macinfo  0 : { *(.debug_macinfo) }
  /* SGI/MIPS DWARF 2 extensions.  */
  .debug_weaknames 0 : { *(.debug_weaknames) }
  .debug_funcnames 0 : { *(.debug_funcnames) }
  .debug_typenames 0 : { *(.debug_typenames) }
  .debug_varnames  0 : { *(.debug_varnames) }
  /* DWARF 3.  */
  .debug_pubtypes 0 : { *(.debug_pubtypes) }
  .debug_ranges   0 : { *(.debug_ranges) }
  /* DWARF 5.  */
  .debug_addr     0 : { *(.debug_addr) }
  .debug_line_str 0 : { *(.debug_line_str) }
  .debug_loclists 0 : { *(.debug_loclists) }
  .debug_macro    0 : { *(.debug_macro) }
  .debug_names    0 : { *(.debug_names) }
  .debug_rnglists 0 : { *(.debug_rnglists) }
  .debug_str_offsets 0 : { *(.debug_str_offsets) }
  .debug_sup      0 : { *(.debug_sup) }
  .gnu.attributes 0 : { KEEP (*(.gnu.attributes)) }
  .riscv.attributes 0 : { KEEP(*(.riscv.attributes)) }
  /DISCARD/ : { *(.note.GNU-stack) *(.gnu_debuglink) *(.gnu.lto_*) }

	/*
	 * Sections we do not need. This program cannot exit, so
	 * fini/destructors are never needed. Exception handling
	 * is not supported.
	 */
	 /DISCARD/	: {
		*(.note.GNU-stack)
		*(.gnu_debuglink)
		*(.gnu.lto_*)
		*(.discard)
		*(.discard.*)
		*(.dtors.*)
		*(.dtors)
		*(.fini_array)
		*(.fini_array.*)
		*(.eh_frame_hdr) *(.eh_frame_entry .eh_frame_entry.*)
		*(.eh_frame) *(.eh_frame.*)
		*(.gcc_except_table .gcc_except_table.*)
		*(.gnu_extab*)
		*(.exception_ranges*)
		*(.text.exit .text.exit.*)
		*crtbegin.o(*)
	}

	. = 0;
	PROVIDE (__executable_start = .);

	/*
	 * Make sure the output binary starts at address 0
	 */
	.null 0 : {
		PROVIDE(___NULL = .);
		KEEP (*(SORT_NONE(.null)))
	} >SRAM

	.init.reset _PC_RESET : ALIGN(4) {
		PROVIDE (___reset = .);
		KEEP (*(SORT_NONE(.init.reset)))
	} >SRAM
	.init.debug _PC_DEBUG : ALIGN(4) {
		PROVIDE (___debug = .);
		KEEP (*(SORT_NONE(.init.debug)))
	} >SRAM
	.init.irq _PC_IRQ : ALIGN(4) {
		PROVIDE (___irq = .);
		KEEP (*(SORT_NONE(.init.irq)))
	} >SRAM

	/*
	 * Put the short data sections in the zero page.
	 * This means the initialized sections aren't contiguous, but
	 * all memory is intialized during FPGA load anyway.
	 */
	. = ALIGN(4);
	__SDATA_BEGIN__ = .;
	.srodata ALIGN(4) : {
		*(.srodata*)
	} >SRAM
	.sdata : {
		*(.sdata .sdata.* .gnu.linkonce.s.*)
	} >SRAM
	.sdata2 : {
		*(.sdata2 .sdata2.* .gnu.linkonce.s2.*)
	} >SRAM

	. = ALIGN(16);
	__BSS_START__ = .;
	PROVIDE (__bss_start = .);
	.sbss (NOLOAD) : ALIGN(16) {
		*(.dynsbss)
		*(.sbss .sbss.* .gnu.linkonce.sb.*)
		*(.scommon)
	} >SRAM
	.sbss2 (NOLOAD) : {
	       *(.sbss2 .sbss2.* .gnu.linkonce.sb2.*)
	} >SRAM

	HIDDEN($assert_zero_page = ASSERT((. <= 2048), "zero page overflow"));

	.bss (NOLOAD) : {
		*(.dynbss)
		*(.bss.*hot* .bss.*early* .gnu.linkonce.b.*)
		*(COMMON)
	} >SRAM

	. = ALIGN(4);
	__BSS_END__ = .;
	__BSS_LEN__ = __BSS_END__ - __BSS_START__;

	__global_pointer$ = 4096; /* (zero) and (gp) can reach 6K total */

	.str.hot : ALIGN(4) {
		*(.rodata*.*hot*.str* .rodata*.*early*.str*)
	} >SRAM
	.rodata.hot : {
		*(.rodata*.*hot* .rodata*.*early* .gnu.linkonce.r.*)
	} >SRAM

	. = ALIGN(4);
	PROVIDE(___text = .);

	.init : ALIGN(4) {
		KEEP (*(SORT_NONE(.init)))
	} >SRAM

	.text.hot : ALIGN(4) {
		*(.text.very.hot*)
		*(.text.*hot* .text.*early*)
		*(.gnu.linkonce.t.*)
	} >SRAM

	/* Modifyable text is in TCM */
	.rwtext : ALIGN(4) {
		PROVIDE (__rwtext_start = .);
		*(.rwtext*)
		PROVIDE (__rwtext_end = .);
	} >SRAM
	PROVIDE (__etext = .);
	PROVIDE (_etext = .);

	.preinit_array    : {
		PROVIDE_HIDDEN (__preinit_array_start = .);
		KEEP (*(.preinit_array))
		PROVIDE_HIDDEN (__preinit_array_end = .);
	}
	/* Are these necessary/supportable? */
	  .jcr          : { KEEP (*(.jcr)) } >SRAM
	.data.rel.ro	: {
			*(.data.rel.ro.local* .gnu.linkonce.d.rel.ro.local.*)
			*(.data.rel.ro .data.rel.ro.* .gnu.linkonce.d.rel.ro.*)
	} >SRAM

	.data : {
		__DATA_BEGIN__ = .;
		*(.data .data.* .gnu.linkonce.d.*)
		SORT(CONSTRUCTORS)
	} >SRAM
	.data1          : { *(.data1) } >SRAM
	_edata = .;

	PROVIDE(_end = .);

	. = _end;
	/* TCM stacks */
	.stack (NOLOAD) : {
		KEEP (*(.stack))
	} >SRAM

	HIDDEN($assert_sram_size = ASSERT((. <= SRAM_SIZE), "SRAM overflow"));

	/* Sections in SDRAM */
	. = SDRAM_ADDR;
	__dram_start = .;

	/* Always first in DRAM for remote DMA to find fixed addresses */
	.dram.esplink (NOLOAD) : ALIGN(4096) {
		__esplink_start = .;
		KEEP(*(SORT_NONE(.dram.esplink.head)));
		*(.dram.esplink .dram.esplink.*);
		. = ALIGN(16);
		__esplink_end = .;
	} >DRAM

	. = ALIGN(4096);	/* Align to a flash page */
	__dram_init_start = .;	/* Start of DRAM image in flash */

	/*
	 * The AT(SRAM_SIZE) sets the LMA = position in the output file
	 * so the SDRAM image always immediately follows the SRAM image
	 * in the output, without a potential enormous hole in between.
	 */
	 .dram.abcrom : AT(SRAM_SIZE) ALIGN(4096) {
		__abcrom_start = .;
		KEEP(*(SORT_NONE(.dram.abcrom*)))
		__abcrom_end = .;
	} >DRAM

	.dram.text : ALIGN(4) {
		*(SORT(.text.sorted.*))
		*(.text .stub .text.*)
		*(.text.*unlikely*)
		*(.dram.text*)
	} >DRAM

	.dram.str : ALIGN(4) {
		__dram_str_start = .;
		*(.rodata*.str* .dram.rodata*.str*)
		__dram_str_end = .;
	} >DRAM

	.dram.rodata : ALIGN(4) {
		__dram_rodata_start = .;
		*(.rodata* .dram.rodata*)
		__dram_rodata_end = .;
	} >DRAM

	.dram.init_array : ALIGN(4) {
		PROVIDE_HIDDEN (__init_array_start = .);
		KEEP (*(SORT_BY_INIT_PRIORITY(.init_array.*)
		SORT_BY_INIT_PRIORITY(.ctors.*)))
		KEEP (*(.init_array EXCLUDE_FILE (*crtbegin.o *crtbegin?.o *crtend.o *crtend?.o ) .ctors))
		PROVIDE_HIDDEN (__init_array_end = .);
	} >DRAM

	.dram.data : ALIGN(4) {
		*(.dram.data* .data*)
	} >DRAM

	/* Thread local data initialization section  */
	.tdata : ALIGN(4) {
		PROVIDE_HIDDEN(__tdata_start = .);
		*(.tdata .tdata.* .gnu.linkonce.td.*)
		PROVIDE_HIDDEN(__tdata_end = .);
	} >DRAM

	/* End of data downloaded from flash */
	. = ALIGN(4);
	__dram_init_end = .;
	__dram_init_len = __dram_init_end - __dram_init_start;

	/* .tbss is not allocated anywhere, but put after .tdata */
	.tbss (NOLOAD) : ALIGN(4) {
		    PROVIDE_HIDDEN(__tbss_start = .);
		    *(.tbss .tbss.* .gnu.linkonce.tb.*) *(.tcommon)
		    PROVIDE_HIDDEN(__tbss_end = .);
	} >DRAM

	. = __dram_init_end;

	.dram.bss (NOLOAD) : ALIGN(8) {
		__dram_bss_start = .;
		*(.dram.bss* .bss*)
		/* ROM DMA and its startup check operate on full words. */
		. = ALIGN(4);
		__dram_bss_end = .;
	} >DRAM
	. = ALIGN(8);
	__dram_bss_len = __dram_bss_end - __dram_bss_start;

	/* Like BSS except no need to clear on boot */
	.dram.noinit (NOLOAD) : ALIGN(8) {
		*(.dram.noinit*)
	} >DRAM

	.dram.stack (NOLOAD) : {
		*(.dram.stack*)
	} >DRAM

	. = ALIGN(32);
	PROVIDE(__heap_start = .);
	. = SDRAM_END - DISK_CACHE_SIZE;
	PROVIDE(__heap_end = .);
	PROVIDE(__disk_cache_start = .);
	HIDDEN($assert_heap = ASSERT(__heap_start <= __heap_end,
				    "firmware overlaps disk cache"));
	. = SDRAM_ADDR + SDRAM_SIZE;
	PROVIDE(__disk_cache_end = .);

	__dram_end = .;

	. = __dram_end;

	/* Catch missing sections */
#if 0	/* ld.lld doesn't like this */
	__junk_start = .;
	.junk : {
		*(*)
	}
	__junk_end = .;

	HIDDEN($assert_no_junk = ASSERT(__junk_end == __junk_start, "unknown sections present"));
#endif
}
