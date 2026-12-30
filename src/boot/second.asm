;   SPDX-License-Identifier: GPL-3.0-or-later

BITS 16
ORG 0x7C00

code_segment equ 0x08
kernel_address equ 0x10000
memory_map_buffer equ 0x5000

cli
cld

xor ax, ax
mov ds, ax
mov es, ax
mov ss, ax
mov esp, 0x7C00

mov [boot_drive], dl
lgdt [gdtr_descriptor]

enable_a20:
    in al, 0x92 ; contains info including A20 gate enable bit in bit 1
    or al, 0b10 ; enable to avoid masking bit 20 of the physical address
    out 0x92, al

fill_dap:
    mov eax, [si + 8]
    inc eax             ; leave one sector for vbr: already loaded
    mov [dap + 8], eax
    mov ax, [si + 12]   ; i am aware this technique only works if the number of sectors
    dec ax              ; fit within 16 bits (0 - 65535)
    cmp ax, 0
    jz part_fail
    mov [dap + 2], ax

load_kernel:
    mov ah, 0x42    ; Extended read sectors (0x42)
    mov dl, [boot_drive]
    mov si, dap
    int 0x13    ; BIOS interrupt
    jc kernel_load_fail

mov di, memory_map_buffer + 2   ; es:di -> destination buffer for memory map
xor ebx, ebx                    ; cont value should start with 0
xor si, si                      ; counter: count how many entries are in memory map

.e820_loop:
    mov ax, 0
    mov es, ax              ; Don't trust BIOS it can change segment registers.
    mov eax, 0xE820
    mov edx, 0x534D4150     ; edx: 'SMAP'
    mov ecx, 24             ; ecx: size of entry
    int 0x15
    jc e820_fail                 ; error → stop

    cmp eax, 0x534D4150     ; SMAP should be returned on eax else fail
    jne e820_fail                ; invalid response

    ; Now buffer contains an entry
    add di, 24            ; move to next slot
    inc si

    cmp ebx, 0          ; ebx: continuation value starts and ends with 0, non-zero if more entries exist 
    jne .e820_loop      ; continue if more entries

mov [memory_map_buffer], si ; load the count into the buffer before the entries

switch_to_protected:
    mov eax, cr0    ; cr0 bit 0 enables protected mode
    or eax, 1
    mov cr0, eax

jmp code_segment:protected_mode_entry   ; must do far jump immediately to invalidate old CS cached
                                        ; attributes which don't make sense in protected mode

partition_error db "halt: Partition has no sectors apart from the VBR", 0
part_fail:
    mov si, partition_error
    jmp print_and_fail

kernel_load_error db "halt: failed to load kernel into memory", 0
kernel_load_fail:
    mov si, kernel_load_error
    jmp print_and_fail

e820_fail_msg db "halt: e820 memory mapping failed", 0
e820_fail:
    mov si, e820_fail_msg
    jmp print_and_fail

print_and_fail: ; si should be loaded properly for printing
    call print_string
    jmp $

print_string:   ; print a string before halting if some error occurs 
    cld
    mov ah, 0x0E    ; automatically manages cursor position
    xor bh, bh      ; 'display page': set to 0 that is what we need

    .print_loop:
        lodsb
        test al, al
        jz .done
        int 0x10
        jmp .print_loop

    .done:
        ret

BITS 32 ; switch default encoding of machine code since we are in 32 bit mode now

protected_mode_entry:

mov ax, 0x10
mov ds, ax
mov es, ax
mov fs, ax          ; invalidate all cached segment register values
mov gs, ax
mov ss, ax

; First kernel process stack pointer
mov esp, 0x90000
cld

jmp kernel_address

boot_drive db 0

; GDT entry layout => 0 - 1: Limit lower 16 bits, 2 - 4: Base lower 24 bits, 5: Access byte,
; 6: Flags(upper nibble) | limit higher 4 bits (lower nibble), 7: base upper 8 bits

; Flags nibble => bit 4: software use, 5: for 64-bit code seg, 6: default operand size 0: 16 / 1: 32, 
; 7: limit granularity (0 = bytes, 1 = 4KBs) - set 4 KB unit to get limit upto 4 GB

; Access byte => 0: accessed, 1: exec only 0 / readable(code) 1, read only 0 / writable(data) 1,
; 2: data: direction up 0 / down 1, code: non 0 / conforming 1, 3: 0 data/ 1 code, 4: sys desc like TSS
; (0) / code or data (1), 5-6: DPL, 7: segment present
gdt:
    null_descriptor        dq 0x00_00_00_00_00_00_00_00 ; required
    kernel_code_descriptor dq 0x00_CF_9A_00_00_00_FF_FF  ; flag C: 1100 => 4 kb units, 32 bit op size
    kernel_data_descriptor dq 0x00_CF_92_00_00_00_FF_FF
; Access 0x9A - Readable non conforming ring 0 code, 0x92 - Writable expand up ring 0 data

gdt_size equ ($ - gdt)

gdtr_descriptor:
    limit dw gdt_size - 1
    base dd gdt

align 4
dap:
    db 0x10        ; 0  Size of packet (16 bytes)
    db 0           ; 1  Reserved (must be 0)
    dw 80          ; 2  Number of sectors to read ; pls look here if the kernel seems to randomly crash :)
    dw 0x0000      ; 4  Buffer offset
    dw 0x1000     ; 6  Buffer segment
    dq 1         ; 8  64-bit starting LBA

times 510 - ($ - $$) db 0
dw 0xAA55
