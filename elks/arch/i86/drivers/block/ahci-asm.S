// (ALCI) 32-bit helpers for the AHCI driver (ahci.c), 80386 and later only.
//
// PCI configuration access through mechanism #1 (ports 0xCF8/0xCFC) is
// used at boot only, so it sits in .fartext.init. Reads and writes of the
// controller's registers (memory mapped, usually near 4 GB) use ES with
// base 0 and the 4 GB limit set by enable_unreal_mode(), which the caller
// runs first; they sit with the rest of the driver in .fartext.drv.ahci.
//
// All are FAR functions (see pcnet-asm.S for the frame): bp+6 is the first
// argument. Only AX, BX, DX and their 32-bit halves are touched, and their
// upper halves are cleared before returning to 16-bit code.

    .arch i386,nojumps
    .code16

    .section .fartext.init,"ax",@progbits

// unsigned long __far ahci_pci_rd(unsigned long cfgaddr)  -> DX:AX
    .global ahci_pci_rd
ahci_pci_rd:
    push    %bp
    mov     %sp,%bp
    movl    6(%bp),%eax
    movw    $0xCF8,%dx
    outl    %eax,%dx
    movw    $0xCFC,%dx
    inl     %dx,%eax
    movl    %eax,%edx
    shrl    $16,%edx
    movzwl  %ax,%eax
    pop     %bp
    lret

// void __far ahci_pci_wr(unsigned long cfgaddr, unsigned long val)
    .global ahci_pci_wr
ahci_pci_wr:
    push    %bp
    mov     %sp,%bp
    movl    6(%bp),%eax
    movw    $0xCF8,%dx
    outl    %eax,%dx
    movl    10(%bp),%eax
    movw    $0xCFC,%dx
    outl    %eax,%dx
    xorl    %eax,%eax
    xorl    %edx,%edx
    pop     %bp
    lret

    .section .fartext.drv.ahci,"ax",@progbits

// unsigned long __far ahci_rd(unsigned long addr)  -> DX:AX
    .global ahci_rd
ahci_rd:
    push    %bp
    mov     %sp,%bp
    push    %es
    xorw    %ax,%ax
    movw    %ax,%es
    movl    6(%bp),%ebx
    movl    %es:(%ebx),%eax
    movl    %eax,%edx
    shrl    $16,%edx
    movzwl  %ax,%eax
    xorl    %ebx,%ebx
    pop     %es
    pop     %bp
    lret

// void __far ahci_wr(unsigned long addr, unsigned long val)
    .global ahci_wr
ahci_wr:
    push    %bp
    mov     %sp,%bp
    push    %es
    xorw    %ax,%ax
    movw    %ax,%es
    movl    6(%bp),%ebx
    movl    10(%bp),%eax
    movl    %eax,%es:(%ebx)
    xorl    %eax,%eax
    xorl    %ebx,%ebx
    pop     %es
    pop     %bp
    lret
