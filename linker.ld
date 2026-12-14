OUTPUT_FORMAT("elf32-littlearm")
ENTRY(_start)
MEMORY {
  rom   : ORIGIN = 0x08000000, LENGTH = 32M
  ewram : ORIGIN = 0x02000000, LENGTH = 256K
  iwram : ORIGIN = 0x03000000, LENGTH = 32K
}
SECTIONS {
  .header 0x08000000 : { KEEP(*(.header)) } > rom
  .text : {
    *(.text.boot)
    *(.text*)
    *(.rodata*)
    . = ALIGN(4);
  } > rom
  .data : {
    __data_start = .;
    *(.data*)
    __data_end = .;
  } > ewram AT > rom
  __data_lma = LOADADDR(.data);
  .bss : {
    __bss_start = .;
    *(.bss*)
    *(COMMON)
    __bss_end = .;
  } > ewram
  /DISCARD/ : { *(.comment) *(.note*) *(.ARM.exidx*) *(.eh_frame*) }
}
