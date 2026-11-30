/* Application image for the HDS25S GD32F303VE, started by Owon's bootloader.
   0x08000000-0x0800C7FF bootloader and 0x0807D000-0x0807FFFF per-unit pages are never ours. */
MEMORY
{
  FLASH (rx)  : ORIGIN = 0x0800C800, LENGTH = 0x70800
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 64K
}

ENTRY(reset_handler)
_estack = ORIGIN(RAM) + LENGTH(RAM);

SECTIONS
{
  .vectors : { KEEP(*(.vectors)) } > FLASH
  .text : { *(.text*) *(.rodata*) . = ALIGN(4); } > FLASH
  .ARM.exidx : { *(.ARM.exidx*) } > FLASH

  /* .bss first so main.c's status sits at 0x20000004 whatever .data holds: SWD tools read it there */
  .bss (NOLOAD) : { _sbss = .; . += 4; KEEP(*(.bss.status)) *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > RAM
  ASSERT(status == ORIGIN(RAM) + 4, "status must stay at 0x20000004")
  _sidata = LOADADDR(.data);
  .data : { _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > RAM AT > FLASH
  _image_end = LOADADDR(.data) + SIZEOF(.data);
}
