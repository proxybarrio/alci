/* A program the desktop loads (tools/mkmod.py): code from 0 in a segment
   of its own, the trampolines of tools/ldrhead.S first; data and bss from
   0 of the data segment, moved by the loader. TEXTPAD and DATAPAD shift
   each part so that mkmod.py can find what the loader must fix. */
SECTIONS {
	.text 0x10000 : {
		*(".text!*" ".text.*!")
		. = . + TEXTPAD;
		*(.text.ldrhead)
		*(.text .text$* ".text.*[^&]")
		*(".text&*" ".text.*&")
	}
	.data 0x30000 : {
		*(".nildata!*" ".nildata.*!")
		*(".rodata!*" ".rodata.*!")
		*(".data!*" ".data.*!")
		*(".bss!*" ".bss.*!")
		. = . + DATAPAD;
		*(.nildata .nildata$* ".nildata.*[^&]")
		*(.rodata .rodata$* ".rodata.*[^&]")
		*(.data .data$* ".data.*[^&]")
		. = ALIGN(2);
	}
	.bss : {
		*(.bss .bss$* ".bss.*[^&]")
		*(COMMON)
		*(".nildata&*" ".nildata.*&")
		*(".rodata&*" ".rodata.*&")
		*(".data&*" ".data.*&")
		*(".bss&*" ".bss.*&")
	}
	/DISCARD/ : { *(.comment) *(".discard!*" .discard ".discard&*") }
}
