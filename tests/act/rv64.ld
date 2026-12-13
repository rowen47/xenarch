ENTRY(rvtest_entry_point)
PHDRS {
    text PT_LOAD FILEHDR PHDRS FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    . = 0x10000 + SIZEOF_HEADERS;
    .text : { *(.text.init) *(.text .text.*) *(.rodata .rodata.*) } :text
    . = ALIGN(0x1000);
    .data : { *(.data .data.*) *(.signature) } :data
    .bss : { *(.bss .bss.*) *(COMMON) } :data
}
