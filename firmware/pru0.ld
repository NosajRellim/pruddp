/*
 * pruddp - linker script for the AM335x PRU0 firmware (GNU binutils, pru-ld).
 *
 * Code and data are both linked at address 0, the way TI's own toolchain
 * does it. The Linux pru_rproc loader tells instruction RAM from data RAM by
 * the segment's execute flag, so the image loads on kernels with or without
 * the later fix that strips GNU's usual 0x20000000 IRAM offset. Link with
 * --no-check-sections because the two address spaces overlap on purpose.
 * Explicit PHDRS keep the ELF headers out of the loadable segments.
 *
 * SPDX-License-Identifier: MIT
 */
OUTPUT_FORMAT("elf32-pru", "elf32-pru", "elf32-pru")
OUTPUT_ARCH(pru)
ENTRY(_start)

MEMORY
{
	imem (x)    : ORIGIN = 0x00000000, LENGTH = 8K
	dmem (rw!x) : ORIGIN = 0x00000000, LENGTH = 8K
}

PHDRS
{
	text PT_LOAD FLAGS(5);  /* R + X: instruction RAM */
	data PT_LOAD FLAGS(6);  /* R + W: PRU0 data RAM */
}

SECTIONS
{
	.text : {
		KEEP(*(.text.start))
		*(.text .text.*)
	} > imem :text

	/* remoteproc looks the table up by this exact section name */
	.resource_table : { KEEP(*(.resource_table)) } > dmem :data
	.data : { *(.data .data.* .rodata .rodata.*) } > dmem :data
	.bss  : { *(.bss .bss.* COMMON) } > dmem :data

	/DISCARD/ : { *(.comment) *(.note*) }
}
