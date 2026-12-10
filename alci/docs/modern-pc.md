# Alci 8088 on today's PCs (first trial)

Measured 2026-12-10 on QEMU 8.2 without KVM (software emulation), with the
32 MB hard disk image built by `alci/scripts/mkrelease.sh` from commit
dfb2773. The test: `alci/tests/modern-pc.sh <image>` boots each machine,
logs in, starts `desk` and saves a screenshot.

## 1. Results

| Machine | Firmware | Disk | Login | Desktop (VGA) |
|---|---|---|---|---|
| i440FX (1996 chipset, reference) | SeaBIOS | IDE | 3.1 s | works |
| q35 (ICH9, 2009 chipset) | SeaBIOS | SATA AHCI | 3.4 s | works |
| q35 | SeaBIOS | USB stick on xHCI | 3.5 s | works |
| q35 | UEFI (OVMF), no CSM | SATA AHCI | does not boot (expected) | |
| q35 | UEFI (OVMF) + CSMWrap 3.1.2 | SATA AHCI | 10.8 s | works |

Times are from QEMU's start to the `login:` prompt, firmware included.
Under software emulation they compare machines with each other and with
other systems run the same way; they are not times for real hardware.

The kernel sees the CPU as a P6 class with FPU, 638 KB of main memory and,
with 512 MB in the machine, 64 MB of extended memory used for disk
buffers and the `/dev/ssd` RAM disk.

## 2. The desktop stopped on AHCI and USB disks: a QEMU problem

With SMM on (QEMU's default), every machine with an AHCI or USB boot
disk froze as soon as the EGA or VGA desktop started; CGA and the text
console worked. A boot sector with no Alci code in it shows the same:
set a video mode with INT 10h, then read one sector with INT 13h AH=42h.

| Mode before the read | IDE | AHCI, SMM on | AHCI, SMM off |
|---|---|---|---|
| 03h text, 06h CGA | works | works | works |
| 10h EGA, 12h VGA (planar) | works | stops | works |
| 13h (256 colours) | works | stops | works |

SeaBIOS drives AHCI and xHCI from 32-bit code. Under QEMU it enters
32-bit mode through an SMM trampoline (its SMM code is used on QEMU
only); with the VGA window at A0000 in a graphics mode, the CPU stays in
a loop of SMIs (seen with `info registers`: SMM=1, CS:IP A000:8000, EAX
B5h, ECX 1234h). Moving the VGA memory window to B8000 for the call
(Graphics Controller register 6) cures mode 13h only, so it is not used.

On real machines the firmware's own CSM or SMM code is not SeaBIOS's
QEMU trampoline, so Alci needs no change for this. Every QEMU test of
Alci on a modern machine runs with `-machine ...,smm=off`; SeaBIOS then
switches to 32-bit mode directly.

## 3. Notes for later

- **UEFI-only machines.** CSMWrap needs at least two logical CPUs (it
  keeps one) and Secure Boot off; its authors no longer develop it. It
  is enough for trials; Alci's own small EFI boot program remains the
  way for releases.
- **Extended memory under UEFI.** With CSMWrap the kernel sees 7 MB
  instead of 64 MB: it asks INT 15h AH=88h, which stops at the first
  hole in the memory map (OVMF reserves memory near 8 MB). Reading the
  E820 map would find the rest.
- **No floppy controller.** On q35 the BIOS reports no drive parameters,
  and the kernel still lists `fd0` as a 1.44M drive; reading it fails
  with an I/O error in about two seconds, nothing hangs. It should not be
  listed when the BIOS and the CMOS both report no drive.
