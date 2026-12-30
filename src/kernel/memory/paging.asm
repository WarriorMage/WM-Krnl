BITS 32

global init_paging
global load_fault_virtual_address
global return_page_directory
global flush_tlb_entry

extern kernel_cont
extern kernel_cont2

section .bootstrap

BOOTSTRAP_DIR_ADDR equ 0x90000

init_paging:
    mov eax, BOOTSTRAP_DIR_ADDR
    mov cr3, eax        ; cr3 points to the PD with phy addr    
    mov eax, cr4
    or eax, 0x80    ; enable bit 7 of cr4: page global enable, allows to set global flags to PTEs,
    mov cr4, eax    ; retaining TLB entries across context switches in shared mappings
    mov eax, cr0
    or eax, 0x8000_0000 ; bit 31 of cr0 initializing paging
    mov cr0, eax    ; paging is initialized at this very moment
    jmp kernel_cont ; identity mapping is required to execute this line

section .text

load_fault_virtual_address:
    mov eax, cr2
    ret

; returns the physical address of current page directory
return_page_directory:
    mov eax, cr3
    ret

flush_tlb_entry:
    mov eax, [esp + 4]
    invlpg [eax]
    ret
