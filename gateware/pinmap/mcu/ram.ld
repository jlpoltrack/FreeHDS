/* The mapping program, all in RAM: code at the bottom, the result at a fixed place, the stack at the top */
ENTRY(pm_main)
MEMORY { RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 48K }
SECTIONS
{
  .text : { *(.text.pm_main) *(.text*) *(.rodata*) *(.data*) } > RAM
  .bss (NOLOAD) : { . = ALIGN(4); _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > RAM
  ASSERT(. <= 0x20004000, "code reaches the result")
  .result 0x20004000 (NOLOAD) : { KEEP(*(.result)) } > RAM
  ASSERT(. <= 0x20008000, "result reaches the stack")
}
