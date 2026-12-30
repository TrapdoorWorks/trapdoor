ENTRY(_start)
SECTIONS
{
    . = 0x45000000;
    .text : { *(.text.start) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) *(.got*) }
    . = ALIGN(8);
    .bss : { __bss_start = .; *(.bss*) *(COMMON) . = ALIGN(8); __bss_end = .; }
    . = ALIGN(16);
    . += 0x10000;
    __stack_top = .;
    . += 0x4000;
    __fault_stack_top = .;
    ASSERT(. <= 0x46000000, "the program runs into the USB controller's memory")
}
