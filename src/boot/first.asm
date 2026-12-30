;   SPDX-License-Identifier: GPL-3.0-or-later

; BITS specifies which mode to assume in default for NASM while emitting machine instructions
; Examples: mov ax, 0x1234 -> B8 34 12 (little endian) -> mov into ax code: B8
;           mov eax; 0x12345678 -> 66 B8 78 65 43 21 (66 - operand size override prefix for 32 bits)
; if BITS 32 was used the prefix would have been used with the mov ax instruction
; The directive does NOT change the actual CPU mode
BITS 16
; ORG mentions relative to what address to emit instructions, here cli is at address 0x7C00 but if
; ORG was mentioned it would be at 0x0000. Note that this is only compile time address, runtime address
; depends on where the code is actually loaded. compile and run time addresses must be consistent for 
; correctness.
ORG 0x7C00

code_segment equ 0x0000
vbr_address equ 0x7C00
active equ 0x80

cli     ; don't want the timer to be firing before the interrupt table is set up you see...
cld

xor ax, ax
mov ds, ax  
mov es, ax
mov ss, ax
mov esp, 0x7C00

mov [boot_drive], dl    ; BIOS stores which drive number it booted off in dl register, save it

read_partition_table:
    mov cl, 4
    mov bx, partition_table      ; bx stores address of an MBR entry
    read_loop:
        cmp byte [bx], active    ; only consider the first active entry
        jz copy_mbr
        add bx, 16
        dec cl
        jnz read_loop
    jmp no_active_fail

selected_partition dw 0

; MBR entry format
; byte 0: boot indicator (active 0x80/ inactive 0x00), bytes 1 - 7: legacy CHS info
; bytes 8 - 11: starting LBA, bytes 12 - 15: total number of sectors

copy_mbr:
    cmp dword [bx + 12], 0
    je empty_active_fail
    mov [selected_partition], bx        ; Save the address of the MBR entry
    add word [selected_partition], 512  ; Add 512 to the address since we are going to relocate
    mov si, 0x7C00
    mov di, 0x7E00
    mov cx, 256
    rep movsw
    jmp code_segment:(load_vbr + 512)

load_vbr:
    mov si, [selected_partition + 512] ; still should add 512 to selected_partition since NASM generated
    mov eax, [si + 8]                  ; instructions to refer to the old label address even though we
    mov [dap + 512 + 8], eax           ; updated the value in there
    mov ah, 0x42                       ; Extended read sectors (0x42)
    mov dl, [boot_drive + 512]
    mov si, dap + 512
    int 0x13                           ; BIOS interrupt
    jc vbr_load_fail             ; sets carry flag on failure
    ; near jump only uses relative displacement to calculate destination so +512 not needed

mov dl, [boot_drive + 512]
mov si, [selected_partition + 512]
jmp code_segment:vbr_address    ; jump to vbr

empty_active_error db "halt: Active partition has no sectors", 0    
empty_active_fail:
    mov si, empty_active_error
    jmp print_and_halt

no_active_error db "halt: No active partitions found", 0    
no_active_fail:
    mov si, no_active_error
    jmp print_and_halt

vbr_load_error db "halt: Failed to load vbr into memory", 0
vbr_load_fail:
    mov si, vbr_load_error + 512
    jmp print_and_halt

print_and_halt:     ; requires appropriate msg pointed to by si
    call print_string
    jmp $

print_string:
    cld
    mov ah, 0x0E
    xor bh, bh

    .print_loop:
        lodsb
        test al, al
        jz .done
        int 0x10
        jmp .print_loop

    .done:
        ret

boot_drive db 0

align 4
dap:
    db 0x10        ; 0  Size of packet (16 bytes)
    db 0           ; 1  Reserved (must be 0)
    dw 1         ; 2  Number of sectors to read
    dw 0x7C00      ; 4  Buffer offset
    dw 0x0000    ; 6  Buffer segment
    dq 0         ; 8  64-bit starting LBA

times 446 - ($ - $$) db 0
partition_table times 64 db 0 ; sfdisk does 0 out unused entries and writes the
dw 0xAA55                      ; 0xAA55 signature but we do it explicitly
; to keep our implementation independent of the partitioning tool
