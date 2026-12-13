/*
 * RAM-only image layout. The ROM bootloader loads every section directly.
 *
 * Internal SRAM is split so that the two cores never contend while streaming:
 *   core 0 code (and everything else)  0x40380000  own instruction bank
 *   core 1 code                         0x40378000  own instruction bank
 *   data, .bss and stacks               0x3FCA0000..0x3FCAFFFF
 *   capture banks 0..3                  0x3FCB0000..0x3FCEFFFF (ADC writer)
 * Capture bank 3 overlaps the ROM's working memory; see libc.c and capture.c.
 * ESP32-RTX-SA: no transmit kernels (the receiver decimates on the chip), core 1's bank ends where the exception vectors
 * start (Makefile) and the SDK's start-up code follows them, the data region is larger for the decimator's taps, and core 1
 * (capture and decimation only) has a smaller stack. Core 1's bank also holds its spectrum's buffers (spectrum.c, not zeroed
 * at start-up), between the vectors and the start-up code.
 */
ENTRY(core0_start)

MEMORY {
    vectors (RX)  : ORIGIN = 0x40374000, LENGTH = 0x4000
    core1   (RX)  : ORIGIN = 0x40378000, LENGTH = 0x4000
    spec    (RW)  : ORIGIN = 0x3FC8B800, LENGTH = 0x1800 /* 0x4037B800 .. 0x4037CFFF as data (Makefile): spectrum.c */
    cold    (RX)  : ORIGIN = 0x4037D000, LENGTH = 0x3000
    core0   (RX)  : ORIGIN = 0x40380000, LENGTH = 0x10000
    data    (RW)  : ORIGIN = 0x3FCA0000, LENGTH = 0x3000
    work    (RW)  : ORIGIN = 0x3FCA3000, LENGTH = 0xD000
    capture (RW)  : ORIGIN = 0x3FCB0000, LENGTH = 0x40000
}

SECTIONS {
    .vectors : ALIGN(1024) { KEEP(*(.vectors)) } > vectors

    /* Start-up code of the SDK clock sources: after the exception vectors (Makefile), in the rest of core 1's bank. */
    .cold_text : ALIGN(16) { *rtc_*.o(.literal .literal.* .text .text.*) *(.cold.*) } > cold

    .text : ALIGN(16) {
        *(.literal .literal.* .text .text.*)
        *(.iram1 .iram1.*)
    } > core0

    .core1_text : ALIGN(16) { *(.core1_text .core1_text.*) } > core1

    .data : ALIGN(16) {
        *(.rodata .rodata.* .data .data.* .sdata .sdata.*)
        *(.dram1 .dram1.*)
    } > data

    .bss (NOLOAD) : ALIGN(16) {
        _bss_start = .;
        *(.bss .bss.* COMMON .sbss .sbss.*)
        . = ALIGN(16);
        _bss_end = .;
    } > work

    .stacks (NOLOAD) : ALIGN(16) {
        . += 0x4000;
        core0_stack_top = .;
        . += 0x1000;
        core1_stack_top = .;
    } > work

    .spec (NOLOAD) : ALIGN(16) { *(.spec_bss) } > spec

    .capture (NOLOAD) : { . += 0x40000; } > capture

    /* Debug information: kept in the ELF, never loaded. */
    .debug_info 0 : { *(.debug_info) }
    .debug_abbrev 0 : { *(.debug_abbrev) }
    .debug_aranges 0 : { *(.debug_aranges) }
    .debug_frame 0 : { *(.debug_frame) }
    .debug_line 0 : { *(.debug_line) }
    .debug_line_str 0 : { *(.debug_line_str) }
    .debug_str 0 : { *(.debug_str) }
    .debug_loc 0 : { *(.debug_loc) }
    .debug_loclists 0 : { *(.debug_loclists) }
    .debug_ranges 0 : { *(.debug_ranges) }
    .debug_rnglists 0 : { *(.debug_rnglists) }

    /DISCARD/ : { *(.comment .note.GNU-stack .eh_frame .xtensa.info .xt.lit .xt.prop .xt.prop.* .xt.lit.*) }
}
