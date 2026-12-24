bits 32
section .multiboot
    align 4
    dd 0x1BADB002
    dd 0x00
    dd -(0x1BADB002 + 0x00)

section .text
global _start
global gdt_flush
global idt_load
global timer_handler_int
global keyboard_handler_int
global inb
global outb

extern kernel_main
extern timer_handler_main
extern keyboard_handler_main

_start:
    cli
    mov esp, stack_space
    call kernel_main
.hang:
    hlt
    jmp .hang

gdt_flush:
    mov eax, [esp + 4]
    lgdt [eax]
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    jmp 0x08:.flush
.flush:
    ret

idt_load:
    mov eax, [esp + 4]
    lidt [eax]
    ret

inb:
    mov edx, [esp + 4]
    in al, dx
    ret

outb:
    mov edx, [esp + 4]
    mov al, [esp + 8]
    out dx, al
    ret

; Hardware Interrupt 32 (IRQ0 - System Timer)
timer_handler_int:
    pushad
    call timer_handler_main
    popad
    iretd

; Hardware Interrupt 33 (IRQ1 - Keyboard)
keyboard_handler_int:
    pushad
    call keyboard_handler_main
    popad
    iretd

section .bss
resb 8192
stack_space:
