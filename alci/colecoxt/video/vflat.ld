/* VIDEO.BIN: one segment from offset 0, the head first, everything in the file */
OUTPUT_FORMAT(elf32-i386)
SECTIONS
{
  . = 0;
  .text : { vhead.o(.text) *(.text) *(.data) *(.bss) }
  /DISCARD/ : { *(.comment) *(.note*) }
}
