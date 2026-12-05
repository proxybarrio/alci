/* flat.ld: links an a88 -mflat module (assembled WITHOUT --32-segelf) as
   one segment starting at offset 0, the table of entries first.

     ia16-elf-as -o mod.o mod.s
     ia16-elf-ld -T flat.ld -o mod.elf mod.o
     ia16-elf-objcopy -O binary mod.elf mod.bin

   mod.elf keeps the symbols (ia16-elf-nm mod.elf gives their offsets);
   mod.bin is the module to load at offset 0 of a segment. */
OUTPUT_FORMAT(elf32-i386)
SECTIONS
{
  . = 0;
  .text : { *(.text) *(.data) *(.bss) }
  /DISCARD/ : { *(.comment) *(.note*) }
}
