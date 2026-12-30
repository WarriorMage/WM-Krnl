#pragma once

#include <stdint.h>
#include "process/syscall.h"

typedef struct __program_info
{
    uint32_t starting_block;
    uint32_t block_count;
} program_info;

void initialize_kernel_process(void);
bool create_idle_proc(void);
bool create_process(program_info program);
void context_switch(uint32_t current_stack_top);
int32_t __sys_exit_process(syscall_args *arguments);
[[noreturn]] void idle(void);
[[noreturn]] void hard_stop(void);

