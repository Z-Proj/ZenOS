/**
 * 
 * @file : /src/libk/core/mem.h
 * @brief : Physical and virtual memory manager - PMM, VMM, kernel heap, and page tables.
 * 
 * This file is a part of the Zen (ZenOS)
 * Operating System, and is released under
 * the terms of the MIT Licensing : Read
 * LICENSE at the root of the repository.
 * 
 * @copyright (c) 2026
 * @author : Rishies2010
 * 
 */

#ifndef MEM_H
#define MEM_H

#include <stdint.h>
#include <stddef.h>

#define PAGE_SIZE 4096
#define KERNEL_VIRT_OFFSET 0xffff800000000000
#define USER_SPACE_BASE 0x400000
#define USER_STACK_TOP 0x800000000000
#define USER_STACK_BASE 0x700000000000ULL
#define USER_SPACE_START 0x400000      
#define USER_SPACE_END   0x800000000000 
#define USER_HEAP_START  0x10000000 

#define PAGE_PRESENT    (1ULL << 0)
#define PAGE_WRITABLE   (1ULL << 1) 
#define PAGE_USER       (1ULL << 2)
#define PAGE_ACCESSED   (1ULL << 5)
#define PAGE_DIRTY      (1ULL << 6)
#define PAGE_SHARED     (1ULL << 9)
#define PAGE_PROTNONE   (1ULL << 8)
#define PAGE_LAZY       (1ULL << 10)
#define PAGE_COW        (1ULL << 11)
#define PTE_ADDR_MASK   0x000FFFFFFFFFF000ULL

typedef struct {
    uint64_t entries[512];
} __attribute__((aligned(4096))) page_table_t;

void tlb_shootdown_init(void);
void tlb_shootdown(void);
void tlb_poll(void);
int vm_copy_to_user(void *dst, const void *src, size_t len);
int vm_fixup_fault(uint64_t *rip);
uint64_t vm_get_pte(page_table_t *pml4, uint64_t virt);
int vm_set_lazy(page_table_t *pml4, uint64_t virt, uint64_t flags);
int vm_handle_fault(uint64_t addr, uint64_t err);
uint64_t vm_user_phys(page_table_t *pml4, uint64_t virt, int write);
void vm_unmap_range(page_table_t *pml4, uint64_t start, size_t pages);
void vm_discard_range(page_table_t *pml4, uint64_t start, size_t pages);
int vm_range_last_used(page_table_t *pml4, uint64_t start, size_t pages);
int vm_range_all_mapped(page_table_t *pml4, uint64_t start, size_t pages);
int vm_range_accessible(page_table_t *pml4, uint64_t start, size_t pages);
int vm_protect_range(page_table_t *pml4, uint64_t start, size_t pages, int prot);
int vm_move_page(page_table_t *pml4, uint64_t from, uint64_t to);

void init_pmm(void);
uint64_t alloc_page(void);
uint64_t alloc_pages(size_t count);
void free_page(uint64_t addr);
void free_pages(uint64_t addr, size_t count);
void page_ref(uint64_t phys);
uint32_t page_refcount(uint64_t phys);
uint64_t get_total_memory(void);
uint64_t get_free_memory(void);
void print_mem_info(int vis);

void init_kernel_heap(void);
void* kmalloc(size_t size);
void kfree(void* ptr);
void* krealloc(void* ptr, size_t size);

void init_vmm(void);
page_table_t* create_page_directory(void);
void map_page(page_table_t* pml4, uint64_t virt, uint64_t phys, uint64_t flags);
int protect_page(page_table_t* pml4, uint64_t virt, uint64_t flags);
void switch_page_directory(page_table_t* pml4);
uint64_t virt_to_phys(page_table_t* pml4, uint64_t virt);
void unmap_page(page_table_t* pml4, uint64_t virt);
page_table_t* clone_page_directory(page_table_t* src);
page_table_t* get_kernel_pml4(void);
void* map_mmio(uint64_t phys, uint64_t size);

void free_page_directory(page_table_t* pml4);
void free_user_pages(page_table_t* pml4);
void vm_count_user(page_table_t* pml4, uint64_t* mapped, uint64_t* resident);
void free_task_address_space(page_table_t* pml4, uint64_t user_start, uint64_t user_end);

#endif
