ENTRY(_start)
MEMORY {
    APP (rwx) : ORIGIN = 0x20400000, LENGTH = 64K
}
SECTIONS {
    .text : { *(.text.start) *(.text*) *(.rodata*) . = ALIGN(4); } > APP
    .data : { *(.data*) } > APP
    .bss (NOLOAD) : {
        . = ALIGN(4);
        __bss_start = .;
        *(.bss*) *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > APP
    __stack_top = ORIGIN(APP) + LENGTH(APP);
    ASSERT(__bss_end <= __stack_top - 16384, "adapter stack overlaps static data")
    /DISCARD/ : { *(.ARM.*) *(.comment) }
}
