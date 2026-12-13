ENTRY(Reset_Handler)

MEMORY {
    FLASH (rx)  : ORIGIN = 0x08010000, LENGTH = 448K
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}

_vector_base = ORIGIN(FLASH);
_estack = ORIGIN(RAM) + LENGTH(RAM);
SECTIONS {
    .isr_vector : {
        KEEP(*(.isr_vector))
        FILL(0xFF)
        . = ORIGIN(FLASH) + 0x200;
    } > FLASH

    .image_header 0x08010200 : {
        KEEP(*(.image_header))
    } > FLASH

    ASSERT(ADDR(.image_header) == ORIGIN(FLASH) + 0x200, "header misplaced")
    ASSERT(SIZEOF(.isr_vector) <= 0x200, "vector table overwrote header")

    .text : {
        *(.text*) *(.rodata*)
        . = ALIGN(4);
    } > FLASH

    _sidata = LOADADDR(.data);
    .data : {
        _sdata = .;
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FLASH

    .bss : {
        _sbss = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    _image_end = LOADADDR(.data) + SIZEOF(.data);
}