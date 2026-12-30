#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "process/syscall.h"
#include "process/process.h"
#include "memory/paging.h"
#include "memory/vir_allocator.h"
#include "memory/phy_allocator.h"
#include "drivers/ata_driver.h"
#include "cpu/interrupt_handler.h"

typedef enum process_state
{
    INVALID, // Keep this as 0 since all entries will have to be INVALID at start
    // Which is what BSS does automatically, change this and won't work
    READY,
    RUNNING,
    _BLOCKED, // For later
} process_state;

typedef struct cleanup
{
    bool pending;
    uint16_t process_id;
} cleanup;

static cleanup to_clean_process;

// For scheduling
typedef struct process
{
    process_state state;
    uint16_t process_id;
    uint32_t page_directory_address;
    uint32_t kernel_stack_top;
} process;

// Process storage
#define IDLE_PROC 0
#define MAX_PROCESSES 256
static process process_list[MAX_PROCESSES];

// Not supposed to return
[[noreturn]] void context_switch_asm(uint32_t new_directory_address, uint32_t new_stack_top);

static uint8_t current_process;

uint8_t find_ready_process(uint8_t current_idx)
{
    for (uint16_t offset = 1; offset <= MAX_PROCESSES; ++offset)
    {
        uint8_t next_idx = (current_idx + offset) % MAX_PROCESSES;
        if (next_idx != IDLE_PROC && process_list[next_idx].state == READY)
            return next_idx;
    }
    return IDLE_PROC;
}

// must appear atomic to other interrupt handlers
void context_switch(uint32_t current_stack_top)
{
    if (process_list[current_process].state == RUNNING) // should not be marked ready when context
        process_list[current_process].state = READY;    // switches because of, say a block
    uint8_t next_process = find_ready_process(current_process);

    if (in_bootstrap)
        in_bootstrap = false;
    else
        process_list[current_process].kernel_stack_top = current_stack_top;

    current_process = next_process;
    process_list[current_process].state = RUNNING;
    context_switch_asm(process_list[current_process].page_directory_address, process_list[current_process].kernel_stack_top);
}

uint8_t assign_process_id(void)
{
    // Start processes at 1 since we assume the initial execution state to be process 0 and also use it for the idle process, 0 is never assigned anyways since idle proc never becomes invalid
    static uint8_t prev_id = 0;
    for (uint16_t offset = 1; offset <= MAX_PROCESSES; ++offset)
    {
        uint8_t next_id = (prev_id + offset) % MAX_PROCESSES;
        // idle_proc exclusion is just as a defense and clarity.
        if (next_id != IDLE_PROC && process_list[next_id].state == INVALID)
        {
            prev_id = next_id;
            return next_id;
        }
    }

    return 0; // 0 marker for failure
}

bool load_program_to_memory(directory_location process_directory, program_info program)
{
    size_t page_count = program.block_count / 8 + residue(program.block_count, 8); // page size = 8 * sector size
    uint32_t allocated_frame;

    for (size_t i = 0; i < page_count; ++i)
    {
        if (!(allocated_frame = map_page_to_frame(process_directory.directory_va, (i + 1) * PAGE_SIZE))) // leave first page unmapped
            return false;

        void *virtual_page = map_frame_to_page(allocated_frame);

        // SHOULD change to use the generic block layer
        ata_read_sectors(program.starting_block + (i * 8), (i == page_count - 1) ? program.block_count - (i * 8) : 8, virtual_page);
        unmap_mftp_page(virtual_page);
    }
    return true;
}

uint32_t setup_new_stack(uint32_t new_directory_address, bool idle);

bool create_idle_proc(void)
{
    directory_location idle_directory = setup_page_directory_process();
    if (!idle_directory.directory_va)
        return false;
    map_kernel_into_process(idle_directory.directory_va);
    if (!initialize_kstack_map(idle_directory.directory_va))
        return false;

    uint32_t new_stack_top = setup_new_stack((uint32_t)idle_directory.directory_pa, true);
    process_list[IDLE_PROC] = (process){READY, IDLE_PROC, (uint32_t)idle_directory.directory_pa, new_stack_top};
    return true;
}

bool create_process(program_info program)
{
    uint16_t received_pid = assign_process_id();
    if (received_pid == 0)
        return false;

    directory_location process_directory = setup_page_directory_process();
    if (!process_directory.directory_va)
        return false;

    map_kernel_into_process(process_directory.directory_va);
    if (!initialize_kstack_map(process_directory.directory_va))
        return false;
    if (!load_program_to_memory(process_directory, program))
        return false;

    if (!map_page_to_frame(process_directory.directory_va, PSTACK_BASE - PAGE_SIZE))
        return false;

    uint32_t new_stack_top = setup_new_stack((uint32_t)process_directory.directory_pa, false);
    process_list[received_pid] = (process){READY, received_pid, (uint32_t)process_directory.directory_pa, new_stack_top};
    return true;
}

int32_t __sys_exit_process(syscall_args *arguments)
{
    (void)arguments; // to shut up the compiler
    // not freeing kernel space per process pages here, that in dead_process_cleanup()
    // technically i can free user tables there as well but why not here
    for (size_t i = 0; i < (KERNEL_BASE / (PAGE_SIZE * ENTRIES_PER_PAGE_TABLE)); ++i)
    {
        page_directory_entry d_entry = (PAGE_DIRECTORY_ADDR)[i];
        if (d_entry & IS_PRESENT)
        {
            page_table_entry *t_address = PAGE_TABLE_BASE + i * ENTRIES_PER_PAGE_TABLE;
            for (size_t j = 0; j < ENTRIES_PER_PAGE_TABLE; ++j)
            {
                page_table_entry t_entry = t_address[j];
                if (t_entry & IS_PRESENT)
                {
                    return_frame(t_entry & (~0xFFF));
                    t_address[j] = 0;
                }
            }
            return_frame(d_entry & (~0xFFF));
            (PAGE_DIRECTORY_ADDR)[i] = 0;
        }
    }

    // can't free the directory within the process or else the execution will fuck up like me in my life

    clear_interrupts();
    process_list[current_process].state = INVALID; // we get messed up if timer
    to_clean_process.pending = true;               // ticks in middle of these operations
    to_clean_process.process_id = current_process;
    set_interrupts();

    idle(); // wait for the timer and escape

    return 0; // shut up the compiler it actually never returns
}

void dead_process_cleanup(void)
{
    if (!to_clean_process.pending)
        return;

    // if timer ticks middle way, we can possibly double free frames, but we don't have
    // to worry here since we are inside isr_32 where IF = 0 anyways

    // process INVALID, but contains a valid PD since yet to be cleaned up
    uint32_t page_directory_pa = process_list[to_clean_process.process_id].page_directory_address;
    page_directory_entry *page_directory_va = map_frame_to_page(page_directory_pa);

    // any failure in functions such as mftp here is unrecoverable, frames may be leaked

    // last recursive entry is just the directory, cleaned at last
    // KERNEL_BASE to PAGE_MAP_END uses shared pages and tables don't clean them up
    for (size_t i = (PAGE_MAP_END / (PAGE_SIZE * ENTRIES_PER_PAGE_TABLE)); i < 1023; ++i)
    {
        page_directory_entry d_entry = page_directory_va[i];
        if (d_entry & IS_PRESENT)
        {
            uint32_t page_table_pa = d_entry & (~0xFFF);
            page_table_entry *page_table_va = map_frame_to_page(page_table_pa);
            for (size_t j = 0; j < ENTRIES_PER_PAGE_TABLE; ++j)
            {
                page_table_entry t_entry = page_table_va[j];
                if (t_entry & IS_PRESENT)
                {
                    return_frame(t_entry & (~0xFFF));
                    // don't need to zero entries, that directory and tables are dead anyways
                }
            }
            return_frame(d_entry & (~0xFFF));
        }
    }

    return_frame(page_directory_pa);
    to_clean_process.pending = false;
}
