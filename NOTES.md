# KovidOS — Complete Master Kernel Handbook
**Author:** Kovid (Age 10) | **Architecture:** 32-bit x86 Bare-Metal (Protected Mode)

## 1. Memory Map
- `0x000A0000` — VGA Mode 13h (`320x200x256`) Pixel Buffer & Plane 2 Font Memory (8,192 bytes)
- `0x000B8000` — VGA Text Mode Buffer (`80x25` `uint16_t` cells: `(color << 8) | char`)
- `0x00100000` — Kernel Binary (`1 MB` load address via `linker.ld`)
- `0x00200000` — Dynamic Kernel Heap (`kmalloc` bump allocator starting at `2 MB`)

## 2. Hardware I/O Ports
- `0x20`/`0x21`, `0xA0`/`0xA1` — 8259 PIC Interrupt Controllers (remapped IRQs `0-15` -> Int `32-47`)
- `0x40`, `0x43` — PIT System Timer (`100 Hz` tick rate on IRQ0 / Int `32`)
- `0x42`, `0x61` — PC Speaker Audio Tone Generator (`beep`, `piano`)
- `0x60`, `0x64` — PS/2 Keyboard Controller (IRQ1 / Int `33`, Shift/CapsLock, `0xFE` CPU reset)
- `0x70`, `0x71` — CMOS / RTC Real-Time Clock (`time`) & Extended RAM Size (`ramsize`)
- `0x3C0`-`0x3DF` — VGA Registers (Mode `03h` <-> Mode `13h` switching + Plane 2 `GC 0x04` font backup/restore)
- `0xCF8`, `0xCFC` — PCI Configuration Bus Scanner (`pci`)
- `0x604`, `0xB004` — ACPI Power Off (`shutdown`)

## 3. Shell Commands
- **Hardware & System:** `help`, `sysinfo`, `cpuinfo`, `pci`, `ramsize`, `uptime`, `time`, `bench`, `clear`, `reboot`, `shutdown`
- **Multitasking & Storage:** `tasks`, `memtest`, `memdump`, `ls`, `write <file> <text>`, `edit <file>`, `cat <file>`
- **Graphics, Audio & Apps:** `gui`, `matrix`, `theme <matrix|blue|amber|classic>`, `piano`, `beep`, `calc <a op b>`, `guess`
