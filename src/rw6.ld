/* Compact ET_REL / ET_DYN layout for Redmi Watch 6 NuttX loadable module */
ENTRY(module_initialize)

SECTIONS
{
    .text : { *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : {
        *(SORT(.data.0*))
        *(.data .data.*)
    }
    .bss : { *(.bss .bss.* COMMON) }

    .init_array : {
        KEEP(*(.init_array))
        KEEP(*(.init_array.*))
    }

    .fini_array : {
        KEEP(*(.fini_array))
        KEEP(*(.fini_array.*))
    }
}
