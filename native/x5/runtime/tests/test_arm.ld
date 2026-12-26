ENTRY(test_main)
SECTIONS
{
  . = 0x02100000;
  .text : {
    *(.text*)
    *(.rodata*)
    *(.glue_7*)
    *(.glue_7t*)
    *(.v4_bx*)
  }
  . = ALIGN(4);
  .data : { *(.data*) }
  . = ALIGN(4);
  .bss : {
    __bss_start = .;
    *(.bss*)
    *(COMMON)
    __bss_end = .;
  }
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) }
}
