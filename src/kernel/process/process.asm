section .text

global setup_new_stack
global context_switch_asm
global idle
global hard_stop
extern dead_process_cleanup

; switch_cr3:
;     mov eax, [esp + 4]
;     mov cr3, eax
;     ret

setup_new_stack:
    push ebx    ; saving ebx makes the two arguments go to offset of 8, and 12 respectively.
    ; is the new stack for a user or kernel context?
    mov ebx, [esp + 12]
    ; New page directory address given as argument
    mov eax, [esp + 8]
    mov ecx, cr3
    mov edx, esp
    mov cr3, eax
    mov esp, 0xFFC00000     ; per-process kernel stack base

    test bl, bl             ; idle set?
    jne .kernel_push

    .user_push:
        ; Push EIP, CS and EFLAGS, SS, ESP to be popped by iretd
        push 0x23       ; user SS selector -> index 4 in GDT
        push 0xC0000000 ; user esp
        push 0x202      ; flags with IF = 1
        push 0x1B       ; user CS
        push 0x00001000 ; program entry point EIP at page 2 since we invalidated NULL
        ; segment registers to be popped
        times 4 push 0x23
        jmp .push_end

    .kernel_push:
        ; skip SS and ESP if ring 0 thread
        push 0x202      ; flags with IF = 1
        push 0x08       ; kernel CS
        push idle       ; program entry point idle()
        times 4 push 0x10
    .push_end

    ; Push all the 8 GPRs to be later popped by popad
    times 8 push 0
    mov eax, esp ; return the new stack top
    ; Restore the old directory
    mov cr3, ecx
    mov esp, edx
    pop ebx
    ret

extern after_return_32

context_switch_asm:
    mov eax, [esp + 4]
    mov esp, [esp + 8]
    mov cr3, eax
    call dead_process_cleanup
    jmp after_return_32

; THIS FUNCTION SHOULD NEVER BE EXPLICITLY CALLED IT IS ONLY FOR THE IDLE PROCESS
idle:
    hlt
    jmp idle

hard_stop:
    cli
    trap:
        hlt
        jmp trap   ; ensure that the CPU is halted again if woken by say, an NMI
