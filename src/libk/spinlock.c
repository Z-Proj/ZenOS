/**
 * 
 * @file : /src/libk/spinlock.c
 * @brief : Spinlock primitives with IRQ save/restore for SMP synchronization.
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

#include "spinlock.h"
#include <stdint.h>
#include "core/mem.h"

void spinlock_init(spinlock_t *lock)
{
    lock->locked = 0;
    lock->saved_rflags = 0;
}

static inline uint64_t _flags_cli(void)
{
    uint64_t rflags;
    __asm__ volatile(
        "pushfq\n\t"
        "pop %0\n\t"
        "cli"
        : "=r"(rflags)
        :
        : "memory");
    return rflags;
}

static inline void _flags_restore(uint64_t rflags)
{
    if (rflags & 0x200)
        __asm__ volatile("sti" ::: "memory");
}

static inline void _spin_wait(spinlock_t *lock)
{
    while (__sync_lock_test_and_set(&lock->locked, 1))
    {
        while (lock->locked)
        {
            tlb_poll();
            __asm__ volatile("pause" ::: "memory");
        }
    }
}

void spinlock_acquire(spinlock_t *lock)
{
    uint64_t rflags = _flags_cli();
    while (__sync_lock_test_and_set(&lock->locked, 1))
    {
        _flags_restore(rflags);
        while (lock->locked)
        {
            tlb_poll();
            __asm__ volatile("pause" ::: "memory");
        }
        rflags = _flags_cli();
    }
    lock->saved_rflags = rflags;
}

void spinlock_release(spinlock_t *lock)
{
    uint64_t rflags = lock->saved_rflags;
    __sync_lock_release(&lock->locked);
    _flags_restore(rflags);
}

void spinlock_release_noirq(spinlock_t *lock)
{
    __sync_lock_release(&lock->locked);
}

void spinlock_acquire_raw(spinlock_t *lock)
{
    _spin_wait(lock);
}

void spinlock_release_raw(spinlock_t *lock)
{
    __sync_lock_release(&lock->locked);
}

uint64_t spinlock_acquire_irqsave(spinlock_t *lock)
{
    uint64_t rflags = _flags_cli();
    _spin_wait(lock);
    return rflags;
}

void spinlock_release_irqrestore(spinlock_t *lock, uint64_t rflags)
{
    __sync_lock_release(&lock->locked);
    _flags_restore(rflags);
}
