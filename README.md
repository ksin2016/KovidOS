# KovidOS v2.0 — 32-bit x86 Bare-Metal Operating System Kernel
Built from scratch in C and x86 Assembly at age 10.

## Key Features
- **Hybrid UEFI & Legacy BIOS Boot:** Multiboot GRUB bootloader supporting both 64-bit UEFI (`grub-efi-amd64-bin`) and Legacy BIOS, with a custom linker script (`1MB` load address), 32-bit GDT, IDT, and remapped 8259 PIC.
- **Graphics & Display:** `80x25` VGA text driver (`0xB8000`) with scrolling & color themes, plus live switching into VGA Mode 13h (`320x200` 256-color pixel graphics at `0xA0000`) with 8KB Plane 2 hardware font backup/restore.
- **Hardware Drivers:** Full PS/2 Keyboard driver (Shift + Caps Lock), 100Hz PIT System Timer, CMOS Real-Time Clock (`time`), Extended RAM detector (`ramsize`), PCI Bus Scanner (`pci`), and PC Speaker Audio Synth (`beep`, `piano`).
- **OS Utilities:** Dynamic heap allocator (`kmalloc` at `0x200000`), in-memory RAM filesystem (`ls`, `write`, `edit`, `cat`), CPUID detector (`cpuinfo`), built-in calculator (`calc`), CPU benchmark (`bench`), Matrix screensaver (`matrix`), and ACPI/keyboard-controller power management (`reboot`, `shutdown`).

## Prerequisites & Build (Ubuntu / WSL2)
```bash
sudo apt install -y build-essential gcc-multilib nasm grub-pc-bin grub-efi-amd64-bin grub-common xorriso mtools qemu-system-x86
nasm -f elf32 boot.s -o boot.o
gcc -m32 -ffreestanding -fno-stack-protector -fno-pic -c kernel.c -o kernel.o
ld -m elf_i386 -T linker.ld -o iso/boot/kernel.bin boot.o kernel.o
grub-mkrescue -o kovidos.iso iso
qemu-system-i386 -cdrom kovidos.iso -audiodev pa,id=snd0 -machine pcspk-audiodev=snd0
```
