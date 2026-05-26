/*
 * @file kernel.ld
 * @brief Linker script for xv6 kernel (RISC-V).
 *
 * Defines memory layout of kernel sections.
 * Kernel is loaded at physical address 0x80000000,
 * where QEMU jumps when using -kernel option.
 *
 * OS principles: code/data placement, entry point.
 *
 * @see entry.S, start.c
 */

OUTPUT_ARCH("riscv")       /* target architecture: RISC-V */
ENTRY(_entry)              /* entry point: _entry label (from entry.S) */

SECTIONS
{
    /*
     * Place kernel at 0x80000000,
     * where QEMU jumps after loading.
     */
    . = 0x80000000;

    /* Code section */
    .text :
    {
        *(.text)               /* all code from .text sections */
        . = ALIGN(0x1000);     /* align to 4 KB */
        *(trampsec)            /* trampoline section (user/kernel switching) */
    }

    /* Align for etext symbol (end of text) */
    . = ALIGN(0x1000);
    PROVIDE(etext = .);        /* etext symbol (accessible in C as extern char etext[]) */

    /* Data section (initialized global variables) */
    .data : {
        *(.data)
    }

    /* BSS section (uninitialized global variables) */
    .bss : {
        *(.bss)
        *(.sbss*)
        PROVIDE(end = .);      /* end symbol (boundary of free memory) */
    }
}