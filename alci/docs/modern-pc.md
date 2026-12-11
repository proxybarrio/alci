# Alci 8088 on today's PCs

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
  and the kernel listed `fd0` as a 1.44M drive anyway; reading it failed
  with an I/O error in about two seconds. Fixed 2026-12-11 (section 4).

## 4. Faster boot and native AHCI (2026-12-11)

Measured on q35 with the newest CPU model QEMU offers (`GraniteRapids`,
also `-cpu max`): power on to `login:` went from 3.3 s to 0.35 s. Figures
in `alci/RESULTS.md`.

- **MBR (`bootblocks/mbr.S`).** The boot manager waited 50 ticks (2.75 s)
  for a key on every boot. It now boots the active partition at once;
  the partition menu (`F1234>`) opens when Shift, Ctrl or Alt is held, or
  a key is already waiting, as the MBR starts. Also 2.6 s less on the
  86Box XT and AT.
- **IDE probe (`idequery.c`).** On a machine whose SATA controller runs in
  AHCI mode the legacy IDE ports float and the status register reads
  0xFF; the probe took that as "busy" and waited its full 300 ms. It now
  stops at once on 0xFF, the ATA rule for "no controller".
- **Floppy count (`bios.c`).** When INT 13h AH=08h fails on an AT class
  machine and CMOS register 10h lists no drive, no floppy is listed.
- **AHCI driver (`ahci.c`, `ahci-asm.S`, `CONFIG_BLK_DEV_AHCI`).** For 386
  and later. The BIOS still finds and boots the disk; at boot the driver
  looks for an AHCI controller on PCI buses 0 to 7, and takes over a
  BIOS hard disk only when its first sector, read through the BIOS and
  through exactly one running AHCI port, is the same. It then builds the
  READ/WRITE DMA EXT command itself in slot 0 of the command list the
  firmware gave the port (so the BIOS can still use the port) and the
  controller moves the data by DMA straight into the buffer, also a
  buffer in extended memory, without the copy through `DMASEG`. Registers
  are reached in unreal mode. Any error gives the disk back to the BIOS
  for good. The code (608 bytes) sits in `.fartext.drv.ahci`, given back
  at boot when no disk is taken over. With the driver the disk no longer
  goes through SeaBIOS, so the desktop also works on QEMU with SMM on.
  It is on in `alci/elks-modern.config` only: `alci/elks.config` (the
  8088 builds) leaves it out, so resident memory there is unchanged.
  Checked: boot and desktop on i440FX IDE (not taken over), q35 AHCI,
  q35 with two disks, q35 from USB (not taken over), UEFI + CSMWrap;
  164 programs copied and a 6 MB file written through the driver, read
  back byte for byte from the image, `fsck.minix` clean.

To build a hard disk image with the driver, use `alci/elks-modern.config`
in place of `alci/elks.config` for the kernel (copy it to `.config`,
`yes '' | make config`, `make all`, then the hd32 steps of
`mkrelease.sh`).
