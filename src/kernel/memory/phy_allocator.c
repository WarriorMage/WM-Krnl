#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "process/process.h"
#include "memory/paging.h"
#include "memory/phy_allocator.h"
#include "misc/utilities.h"

#define MEMORY_MAP_BUFFER 0x5000
bool in_bootstrap = true;

extern uint32_t __kernel_start; // linker symbols
extern uint32_t __kernel_end;
extern uint32_t __kernel_end_lma;
extern uint32_t __bss_start;
extern uint32_t __bss_end;

typedef struct memory_map_entry
{
    uint64_t base;
    uint64_t length;
    uint32_t type;
    uint32_t _acpi_ext; // we have not checked if this was returned, so do NOT use
} memory_map_entry;

typedef struct usable_region
{
    uint64_t base;
    uint64_t length;
} usable_region;

#define MAP_ENTRIES_BOUND 64                    // WM-Krnl only supports upto MAP_ENTRIES_BOUND fragmented memory
memory_map_entry memory_map[MAP_ENTRIES_BOUND]; // to the full extent or else some regions may be cut
uint16_t memory_map_entry_count;
usable_region usable_regions[MAP_ENTRIES_BOUND]; // i didn't know any better to do since i can't
uint16_t usable_region_count;                    // dynamically allocate memory from heap rn, this function is necessary
                                                 // for even setting up the heap

void read_memory_map_buffer(void)
{
    memory_map_entry_count = *(uint16_t *)MEMORY_MAP_BUFFER;
    memory_map_entry *entry = (memory_map_entry *)(MEMORY_MAP_BUFFER + 2);

    for (uint16_t count = 0; count < MIN(memory_map_entry_count, MAP_ENTRIES_BOUND); ++count)
    {
        memory_map[count] = *entry;
        if (memory_map[count].type == 1) // 1 denotes usable, add it to the usable regions list
        {
            usable_regions[usable_region_count].base = memory_map[count].base;
            usable_regions[usable_region_count].length = memory_map[count].length;
            usable_region_count++;
        }
        entry++;
    }
}

uint32_t align_up(uint32_t original)
{
    // 4095 moves into the next page if offset not 0 else stay
    // in the same page after aligning up since it is entirely free.
    return (original + 4095) & ~0xFFF;
}
uint32_t align_down(uint32_t original)
{
    // Similar. Simple as well.
    return original & ~0xFFF;
}

// we are using a bitmap here, free page list is another alternative.

#define BITMAP_SIZE (128 * 1024) // max bitmap size in 4 GB systems
uint8_t bitmap[BITMAP_SIZE];
size_t bitmap_size_in_bytes;
uint64_t max_address;

size_t kernel_table_pages;

void setup_allocator(void)
{
    for (size_t i = 0; i < MIN(memory_map_entry_count, MAP_ENTRIES_BOUND); ++i)
    {
        uint64_t end_address = memory_map[i].base + memory_map[i].length;
        if (end_address > max_address)
            max_address = end_address;
    }
    if (max_address > UINT32_MAX)
        max_address = UINT32_MAX;

    bitmap_size_in_bytes = align_down(max_address) / PAGE_SIZE / 8;
    for (size_t i = 0; i < bitmap_size_in_bytes; ++i)
    {
        bitmap[i] = 0xFF; // it is ok if i miss out on using upto last 7 pages they will mostly be reserved anyways.
    }

    for (size_t i = 0; i < usable_region_count; ++i)
    {
        size_t j = align_up(usable_regions[i].base);
        for (; j < usable_regions[i].base + usable_regions[i].length; j += PAGE_SIZE)
            bit_set(bitmap, j / PAGE_SIZE, FREE);

        if (j > usable_regions[i].base + usable_regions[i].length) // if last page was partial
        {
            j -= PAGE_SIZE;
            bit_set(bitmap, j / PAGE_SIZE, USED);
        }
    }
    // bit_set(bitmap, BOOTSTRAP_DIR_ADDR / PAGE_SIZE, USED); -> not needed since i am only allocating
    // over 1M during bootstrap, after bootstrap should not use this
    bit_set(bitmap, 0, USED); // NULL is used for bug catching

    kernel_table_pages = ((size_t)(&__kernel_end - 1) / (PAGE_SIZE * ENTRIES_PER_PAGE_TABLE)) - (KERNEL_BASE / (PAGE_SIZE * ENTRIES_PER_PAGE_TABLE)) + 1;

    for (size_t i = align_down((uint32_t)&__kernel_start); i < align_up((uint32_t)&__kernel_end_lma) + (kernel_table_pages * PAGE_SIZE); i += PAGE_SIZE)
        bit_set(bitmap, i / PAGE_SIZE, USED);
}

void *allocate_frame(void)
{
    // stay safe and avoid 1st MB since we allocated quite a few stuff there
    for (size_t i = (in_bootstrap ? 0x100000 / PAGE_SIZE : 1); i < bitmap_size_in_bytes * 8; ++i)
    // after bootstrap we don't need those structures, we shouldn't if things are correct
    // start with 1, since we have reserved NULL for failure
    {
        if (bit_get(bitmap, i) == FREE)
        {
            bit_set(bitmap, i, USED);
            return (void *)(i * PAGE_SIZE);
        }
    }

    return NULL; // Zero frame invalid, used to catch bugs
}

bool return_frame(uint32_t frame_address)
{
    frame_address &= ~0xFFF; // caller can give any address within the frame, align it to the frame size

    if ((frame_address == (uint32_t)NULL || frame_address == BOOTSTRAP_DIR_ADDR && in_bootstrap) || frame_address >= max_address || (frame_address >= align_down((uint32_t)&__kernel_start) && frame_address < (uint32_t)&__kernel_end_lma + (kernel_table_pages * PAGE_SIZE)))
        return false; // bootstrap dir freeable after out of bootstrap

    bool returnable = false;
    for (size_t i = 0; i < usable_region_count; ++i)
    {
        if (frame_address >= usable_regions[i].base && frame_address < align_down(usable_regions[i].base + usable_regions[i].length))
        {
            returnable = true;
            break;
        }
    }
    if (!returnable)
        return false;
    size_t bitmap_entry = frame_address / PAGE_SIZE;
    if (bit_get(bitmap, bitmap_entry) == FREE)
        return false; // Double free attempt

    bit_set(bitmap, bitmap_entry, FREE);
    return true;
}
