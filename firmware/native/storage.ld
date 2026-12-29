ENTRY(save)
SECTIONS {
    . = service;
    .text : { *(.text.entry) *(.text*) *(.rodata*) }
    . = ALIGN(4);
    code_end = .;
    .bss (NOLOAD) : { *(.bss*) *(COMMON) }
    data_end = .;
    ASSERT(data_end <= (DEFINED(sd5_glyph_id) ? 0x2079a000 : service + 0x8000), "SD service exceeds reserved RAM")
    /DISCARD/ : { *(.comment) *(.note*) *(.ARM.exidx*) *(.ARM.extab*) }
}
