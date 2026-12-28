/**
 * 
 * @file : /src/kernel/sched.c
 * @brief : Round-robin with per-CPU queues, futexes, fork, and signals.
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

#include "../drv/local_apic.h"
#include "sched.h"
#include "../libk/core/perm.h"
#include "../drv/vga.h"
#include "../libk/core/mem.h"
#include "../libk/core/socket.h"
#include "../libk/string.h"
#include "../libk/debug/log.h"
#include "../libk/spinlock.h"
#include "../cpu/gdt.h"
#include "../cpu/smp.h"
#include "../drv/keyboard.h"
#include "../drv/hpet.h"
#include "signal.h"
#include "../libk/debug/serial.h"

static inline int task_slice(const task_t *t)
{
    int slice = TIME_SLICE * (20 - t->nice) / 20;
    return slice > 0 ? slice : 1;
}

static task_t *task_list_head = NULL;
static uint64_t next_pid = 0;
static uint64_t task_count = 0;
static spinlock_t sched_lock = {0};
static spinlock_t process_lock = {0};
static volatile int scheduler_enabled = 0;
static uint32_t next_user_cpu = 0;
static volatile uint64_t sched_ticks = 0;
static volatile uint32_t io_seq = 0;
static volatile uint32_t io_waiters = 0;
#define IO_CHAN ((const void *)&io_waiters)

static inline void task_make_ready_locked(task_t *t)
{
    t->sleeping = 0;
    t->wait_chan = NULL;
    if (!t->stopped)
        t->state = TASK_READY;
}

uint64_t sched_now_ticks(void)
{
    return __atomic_load_n(&sched_ticks, __ATOMIC_RELAXED);
}

#define USER_SHM_PML4_INDEX ((0x0000500000000000ULL >> 39) & 0x1FF)
#define USER_FB_PML4_INDEX ((0x0000600000000000ULL >> 39) & 0x1FF)

static void task_entry_wrapper(void);

static inline size_t task_stack_pages(void)
{
    return (TASK_STACK_SIZE + PAGE_SIZE - 1) / PAGE_SIZE;
}

static uint64_t alloc_task_kernel_stack(void)
{
    uint64_t phys = alloc_pages(task_stack_pages());
    if (!phys)
        return 0;
    uint64_t virt = phys + KERNEL_VIRT_OFFSET;
    memset((void *)virt, 0, TASK_STACK_SIZE);
    return virt;
}

static void free_task_kernel_stack(uint64_t stack)
{
    if (!stack)
        return;
    free_pages(stack - KERNEL_VIRT_OFFSET, task_stack_pages());
}

typedef struct
{
    task_t *current_task;
    task_t *switching_from;
    registers_t bootstrap_regs;
    page_table_t *active_pml4;
    uint64_t total_ticks;
    uint64_t busy_ticks;
    uint64_t user_ticks;
    uint64_t sys_ticks;
    uint64_t win_busy;
    uint32_t busy_pct;
} sched_cpu_state_t;

static sched_cpu_state_t sched_cpu_state[MAX_CPUS];
static volatile uint32_t kick_pending;

static void kick_idle_cpu(void)
{
    uint32_t n = smp_cpu_count();
    for (uint32_t c = 0; c < n && c < MAX_CPUS; c++)
    {
        task_t *t = sched_cpu_state[c].current_task;
        if (!t || !t->is_idle_task)
            continue;
        if (__atomic_fetch_or(&kick_pending, 1u << c, __ATOMIC_SEQ_CST) & (1u << c))
            continue;
        LocalApicSendFixed((int)smp_cpu_info(c)->lapic_id, SCHED_IPI_VECTOR);
        return;
    }
}

static sched_cpu_state_t *sched_get_cpu_state(uint32_t cpu_index)
{
    if (cpu_index >= MAX_CPUS)
        return &sched_cpu_state[0];

    return &sched_cpu_state[cpu_index];
}

static sched_cpu_state_t *sched_this_cpu_state(void)
{
    return sched_get_cpu_state(smp_current_cpu_index());
}

static int32_t sched_pick_user_cpu_locked(void)
{
    uint32_t cpu_count = smp_cpu_count();
    if (cpu_count == 0)
        return 0;
    if (cpu_count > MAX_CPUS)
        cpu_count = MAX_CPUS;

    uint32_t load[MAX_CPUS] = {0};
    task_t *t = task_list_head;
    if (t)
    {
        do
        {
            if (!t->is_idle_task && t->state != TASK_DEAD &&
                t->pinned_cpu >= 0 && (uint32_t)t->pinned_cpu < cpu_count)
                load[t->pinned_cpu]++;
            t = t->next;
        } while (t != task_list_head);
    }

    uint32_t start = next_user_cpu % cpu_count;
    uint32_t best = start;
    for (uint32_t k = 1; k < cpu_count; k++)
    {
        uint32_t i = (start + k) % cpu_count;
        if (load[i] < load[best])
            best = i;
    }
    next_user_cpu = (start + 1) % cpu_count;
    return (int32_t)best;
}

static task_t *sched_current_task_for_cpu(uint32_t cpu_index)
{
    return sched_get_cpu_state(cpu_index)->current_task;
}

void sched_kick_idle(void)
{
    kick_idle_cpu();
}

static void sched_ipi_handler(registers_t *regs)
{
    (void)regs;
    uint32_t cpu = smp_current_cpu_index();
    __atomic_and_fetch(&kick_pending, ~(1u << cpu), __ATOMIC_SEQ_CST);
    task_t *t = sched_get_cpu_state(cpu)->current_task;
    if (scheduler_enabled && t && t->is_idle_task)
        sched_yield();
}

static void idle_task_loop(void)
{
    for (;;)
    {
        asm volatile("sti" ::: "memory");
        sched_reap_drain();
        asm volatile("hlt" ::: "memory");
    }
}

static page_table_t *fork_clone_user_pml4(page_table_t *src)
{
    if (!src)
        return NULL;

    int downgraded = 0;

    page_table_t *dst = clone_page_directory(get_kernel_pml4());
    if (!dst)
        return NULL;

    for (int pml4_idx = 0; pml4_idx < 256; pml4_idx++)
    {
        uint64_t src_pml4e = src->entries[pml4_idx];
        if (!(src_pml4e & PAGE_PRESENT))
            continue;

        page_table_t *src_pdpt = (page_table_t *)((src_pml4e & 0xFFFFFFFFFFFFF000ULL) + KERNEL_VIRT_OFFSET);

        for (int pdpt_idx = 0; pdpt_idx < 512; pdpt_idx++)
        {
            uint64_t src_pdpte = src_pdpt->entries[pdpt_idx];
            if (!(src_pdpte & PAGE_PRESENT) || !(src_pdpte & PAGE_USER))
                continue;
            if (src_pdpte & (1ULL << 7))
                goto fail;

            page_table_t *src_pd = (page_table_t *)((src_pdpte & 0xFFFFFFFFFFFFF000ULL) + KERNEL_VIRT_OFFSET);

            for (int pd_idx = 0; pd_idx < 512; pd_idx++)
            {
                uint64_t src_pde = src_pd->entries[pd_idx];
                if (!(src_pde & PAGE_PRESENT) || !(src_pde & PAGE_USER))
                    continue;
                if (src_pde & (1ULL << 7))
                    goto fail;

                page_table_t *src_pt = (page_table_t *)((src_pde & 0xFFFFFFFFFFFFF000ULL) + KERNEL_VIRT_OFFSET);

                for (int pt_idx = 0; pt_idx < 512; pt_idx++)
                {
                    uint64_t src_pte = src_pt->entries[pt_idx];
                    if (!(src_pte & (PAGE_PRESENT | PAGE_LAZY | PAGE_PROTNONE)) || !(src_pte & PAGE_USER))
                        continue;

                    uint64_t virt = ((uint64_t)pml4_idx << 39) | ((uint64_t)pdpt_idx << 30) | ((uint64_t)pd_idx << 21) | ((uint64_t)pt_idx << 12);
                    uint64_t src_phys = src_pte & PTE_ADDR_MASK;
                    uint64_t flags = src_pte & ~PTE_ADDR_MASK;

                    if (pml4_idx == USER_SHM_PML4_INDEX || pml4_idx == USER_FB_PML4_INDEX)
                    {
                        map_page(dst, virt, src_phys, flags);
                        if (virt_to_phys(dst, virt) != src_phys)
                            goto fail;
                        continue;
                    }

                    if (!src_phys)
                    {
                        map_page(dst, virt, 0, flags);
                        if (!(vm_get_pte(dst, virt) & (PAGE_LAZY | PAGE_PROTNONE)))
                            goto fail;
                        continue;
                    }

                    page_ref(src_phys);
                    if (!(src_pte & PAGE_SHARED) && (flags & PAGE_WRITABLE))
                    {
                        src_pt->entries[pt_idx] = (src_pte & ~PAGE_WRITABLE) | PAGE_COW;
                        flags = (flags & ~PAGE_WRITABLE) | PAGE_COW;
                        downgraded = 1;
                    }

                    map_page(dst, virt, src_phys, flags);
                    if ((vm_get_pte(dst, virt) & PTE_ADDR_MASK) != src_phys)
                    {
                        free_page(src_phys);
                        goto fail;
                    }
                }
            }
        }
    }

    if (downgraded)
        tlb_shootdown();
    return dst;

fail:
    free_user_pages(dst);
    free_page_directory(dst);
    if (downgraded)
        tlb_shootdown();
    return NULL;
}

static void insert_task_locked(task_t *task)
{
    if (!task_list_head)
    {
        task_list_head = task;
        task->next = task;
    }
    else if (task_list_head->next == task_list_head)
    {
        task_list_head->next = task;
        task->next = task_list_head;
    }
    else
    {
        task_t *old_next = task_list_head->next;
        task_list_head->next = task;
        task->next = old_next;
    }
}

static task_t *create_kernel_task_locked(void (*entry)(void), const char *name, int pinned_cpu, int is_idle_task)
{
    task_t *task = (task_t *)kmalloc(sizeof(task_t));
    if (!task)
        return NULL;

    memset(task, 0, sizeof(task_t));
    task->start_tick = sched_now_ticks();
    fpu_init_state(task->fpu_state);
    task->pid = next_pid++;
    task->pgid = task->pid;
    task->sid = task->pid;
    task->umask = 022;
    strncpy(task->name, name, 63);
    task->name[63] = '\0';
    task->state = TASK_READY;
    task->time_slice_remaining = TIME_SLICE;
    task->stack_size = TASK_STACK_SIZE;
    task->is_kernel_task = 1;
    task->is_idle_task = is_idle_task;
    task->owns_user_pages = 0;
    task->pml4 = get_kernel_pml4();
    task->parent_pid = TASK_NO_PARENT;
    task->term_sig = 0;
    task->chld_notified = 0;
    task->wait_status = 0;
    task->wait_pid_target = -1;
    task->wait_result_pid = -1;
    task->waiting_on_pid = 0;
    task->wait_collected = 0;
    task->pinned_cpu = pinned_cpu;
    task->running_cpu = -1;
    task->last_cpu = -1;

    task->kernel_stack = alloc_task_kernel_stack();
    if (!task->kernel_stack)
    {
        kfree(task);
        return NULL;
    }
    task->user_stack = 0;

    memset(&task->regs, 0, sizeof(registers_t));
    uint64_t stack_top = task->kernel_stack + TASK_STACK_SIZE;
    stack_top &= ~0xFULL;

    task->regs.rip = (uint64_t)task_entry_wrapper;
    task->regs.rbx = (uint64_t)entry;
    task->regs.rbp = stack_top;
    task->regs.userrsp = stack_top;
    task->regs.rflags = 0x202;
    task->regs.cs = 0x08;
    task->regs.ss = 0x10;
    task->regs.ds = 0x10;

    insert_task_locked(task);
    task_count++;
    return task;
}

static task_t *find_task_by_pid_locked(uint64_t pid)
{
    if (!task_list_head)
        return NULL;

    task_t *iter = task_list_head;
    do
    {
        if (iter->pid == pid)
            return iter;
        iter = iter->next;
    } while (iter != task_list_head);

    return NULL;
}

static int task_is_switching_from_locked(task_t *task)
{
    if (!task)
        return 0;

    uint32_t cpu_count = smp_cpu_count();
    if (cpu_count == 0)
        cpu_count = 1;
    if (cpu_count > MAX_CPUS)
        cpu_count = MAX_CPUS;

    for (uint32_t i = 0; i < cpu_count; i++)
    {
        if (sched_cpu_state[i].switching_from == task)
            return 1;
    }

    return 0;
}

void task_exit(void)
{
    task_t *current = sched_current_task();
    if (!current)
        log("A Task exit function returned.", 0, 1);

    __asm__ volatile("cli" ::: "memory");
    current->state = TASK_DEAD;
    log("Task %s exited.", 1, 0, current->name);
    sched_yield();
    log("A Task exit function returned.", 0, 1);
}

static void task_entry_wrapper(void)
{
    task_t *current = sched_current_task();
    if (!current)
    {
        asm volatile("cli; hlt");
        while (1)
            ;
    }
    asm volatile("sti");

    void (*entry)(void) = (void (*)(void))current->regs.rbx;
    if (!entry)
    {
        asm volatile("cli; hlt");
        while (1)
            ;
    }
    entry();
    task_exit();
}

void sched_init(void)
{
    spinlock_init(&sched_lock);
    spinlock_init(&process_lock);
    task_list_head = NULL;
    next_pid = 0;
    task_count = 0;
    scheduler_enabled = 0;
    next_user_cpu = 0;
    for (uint32_t i = 0; i < MAX_CPUS; i++)
    {
        memset(&sched_cpu_state[i], 0, sizeof(sched_cpu_state[i]));
        sched_cpu_state[i].active_pml4 = get_kernel_pml4();
        tss_t *tss = gdt_get_tss(i);
        if (tss)
            tss->rsp0 = 0;
    }
    register_interrupt_handler(SCHED_IPI_VECTOR, sched_ipi_handler, "Scheduler IPI");
    tlb_shootdown_init();
    log("Scheduler initialized.", 4, 0);
}

void sched_start(void)
{
    spinlock_acquire(&sched_lock);
    for (uint32_t i = 0; i < smp_cpu_count(); i++)
    {
        int has_idle = 0;
        task_t *iter = task_list_head;
        if (iter)
        {
            do
            {
                if (iter->is_kernel_task && iter->pinned_cpu == (int32_t)i && strncmp(iter->name, "Idle", 4) == 0)
                {
                    has_idle = 1;
                    break;
                }
                iter = iter->next;
            } while (iter != task_list_head);
        }

        if (!has_idle)
        {
            char idle_name[16];
            snprintf(idle_name, sizeof(idle_name), "Idle-%u", i);
            if (!create_kernel_task_locked(idle_task_loop, idle_name, (int)i, 1))
            {
                spinlock_release(&sched_lock);
                return;
            }
        }
    }
    spinlock_release(&sched_lock);

    log("Scheduler enabled.", 4, 0);
    scheduler_enabled = 1;
    sched_yield();
}

void sched_ap_entry(void)
{
    for (;;)
    {
        if (scheduler_enabled && !sched_current_task())
            sched_yield();
        asm volatile("sti; hlt" ::: "memory");
    }
}

task_t *task_create_user_from_parent(void (*entry)(void), const char *name, page_table_t *pml4, uint64_t user_rsp, int argc, char **argv, char **envp, task_t *parent)
{
    spinlock_acquire(&sched_lock);
    if (task_count >= MAX_TASKS)
    {
        spinlock_release(&sched_lock);
        return NULL;
    }
    task_t *task = (task_t *)kmalloc(sizeof(task_t));
    if (!task)
    {
        spinlock_release(&sched_lock);
        return NULL;
    }
    memset(task, 0, sizeof(task_t));
    task->start_tick = sched_now_ticks();
    fpu_init_state(task->fpu_state);
    task->pid = next_pid++;
    task->pgid = task->pid;
    task->sid = task->pid;
    task->umask = 022;
    strncpy(task->name, name, 63);
    task->name[63] = '\0';
    task->state = TASK_READY;
    task->time_slice_remaining = TIME_SLICE;
    task->stack_size = TASK_STACK_SIZE;
    task->is_kernel_task = 0;
    task->owns_user_pages = 1;
    task->pml4 = pml4;
    task->heap_brk = USER_HEAP_START;
    task->mmap_base = 0x0000200000000000ULL;
    task->argc = argc;
    task->argv = argv;
    task->envp = envp;
    task->parent_pid = parent ? parent->pid : TASK_NO_PARENT;
    if (parent)
    {
        task->pgid = parent->pgid;
        task->sid = parent->sid;
    }
    task->term_sig = 0;
    task->chld_notified = 0;
    task->wait_status = 0;
    task->wait_pid_target = -1;
    task->wait_result_pid = -1;
    task->waiting_on_pid = 0;
    task->wait_collected = 0;
    task->userspace_faults = 0;
    task->last_userspace_fault = 0;
    if (parent && parent->fd_table)
    {
        task->fd_table = fd_table_clone(parent->fd_table);
    }
    else
    {
        task->fd_table = fd_table_alloc();
    }
    if (!task->fd_table)
    {
        kfree(task);
        spinlock_release(&sched_lock);
        return NULL;
    }
    if (parent)
    {
        task->umask = task_vm_owner(parent)->umask;
        task->cred = task_vm_owner(parent)->cred;
        perm_exec_commit(&task->cred);
        strncpy(task->cwd, parent->cwd, sizeof(task->cwd) - 1);
        task->cwd[sizeof(task->cwd) - 1] = '\0';
    }
    else
    {
        strncpy(task->cwd, "/", sizeof(task->cwd) - 1);
        task->cwd[sizeof(task->cwd) - 1] = '\0';
    }
    memset(task->sighandlers, 0, sizeof(task->sighandlers));
    task->sig_pending = 0;
    task->itimer_next = 0;
    task->itimer_interval = 0;
    task->sig_mask = 0;
    task->sas_sp = 0;
    task->sas_size = 0;
    task->pinned_cpu = sched_pick_user_cpu_locked();
    task->running_cpu = -1;
    task->last_cpu = -1;

    task->kernel_stack = alloc_task_kernel_stack();
    if (!task->kernel_stack)
    {
        if (task->fd_table)
            fd_table_free(task->fd_table);
        kfree(task);
        spinlock_release(&sched_lock);
        return NULL;
    }
    task->user_stack = USER_STACK_BASE;

    memset(&task->regs, 0, sizeof(registers_t));
    task->regs.rip = (uint64_t)entry;
    task->regs.rbp = user_rsp;
    task->regs.userrsp = user_rsp;
    task->regs.rflags = 0x202;
    task->regs.cs = 0x23;
    task->regs.ss = 0x1B;
    task->regs.ds = 0x1B;

    insert_task_locked(task);
    log("Created user task: %s (PID %d)", 1, 0, name, task->pid);
    task_count++;

    spinlock_release(&sched_lock);
    return task;
}

task_t *task_create_user(void (*entry)(void), const char *name, page_table_t *pml4, uint64_t user_rsp, int argc, char **argv, char **envp)
{
    return task_create_user_from_parent(entry, name, pml4, user_rsp, argc, argv, envp, NULL);
}

task_t *task_create(void (*entry)(void), const char *name)
{
    spinlock_acquire(&sched_lock);
    if (task_count >= MAX_TASKS)
    {
        spinlock_release(&sched_lock);
        return NULL;
    }
    task_t *task = create_kernel_task_locked(entry, name, -1, 0);
    if (!task)
    {
        spinlock_release(&sched_lock);
        return NULL;
    }
    log("Created kernel task: %s (PID %d)", 1, 0, name, task->pid);
    spinlock_release(&sched_lock);
    return task;
}

static task_t *volatile reap_pending = NULL;

#define ZOMBIE_FDS_MAX 64
static fd_table_t *zombie_fds[ZOMBIE_FDS_MAX];
static volatile int zombie_fds_count = 0;

static void reap_push_pending_locked(task_t *t)
{
    t->next = reap_pending;
    reap_pending = t;
}

int sched_get_cred(uint64_t pid, cred_t *out)
{
    int rc = -1;
    spinlock_acquire(&sched_lock);
    task_t *t = task_list_head;
    if (t)
        do
        {
            if (t->pid == pid && t->state != TASK_DEAD)
            {
                *out = task_vm_owner(t)->cred;
                rc = 0;
                break;
            }
            t = t->next;
        } while (t != task_list_head);
    spinlock_release(&sched_lock);
    return rc;
}

task_t *task_vm_owner(task_t *t)
{
    return (t && t->is_thread && t->group_leader) ? t->group_leader : t;
}

uint64_t task_tgid(task_t *t)
{
    t = task_vm_owner(t);
    return t ? t->pid : 0;
}

static int task_wait_status(task_t *t)
{
    if (t->term_sig > 0)
        return t->term_sig & 0x7f;
    return (t->exit_code & 0xff) << 8;
}

static void notify_parent_sigchld_locked(task_t *parent)
{
    zen_sigaction_t *sa = &parent->sighandlers[SIGCHLD];
    if (sa->handler == SIG_DFL || sa->handler == SIG_IGN || sa->handler == 0)
        return;
    parent->sig_pending |= (1ull << SIGCHLD);
    if (!(parent->sig_mask & (1ull << SIGCHLD)) && parent->state == TASK_BLOCKED && !parent->stopped)
        task_make_ready_locked(parent);
}

static int wait_pid_matches(task_t *waiter, task_t *child, int64_t pid)
{
    if (pid == -1)
        return 1;
    if (pid > 0)
        return child->pid == (uint64_t)pid;
    if (pid == 0)
        return child->pgid == waiter->pgid;
    return child->pgid == (uint64_t)(-pid);
}

#define WAIT_WNOHANG 1
#define WAIT_WSTOPPED 2
#define WAIT_NOEXIT 0x20000000
#define WAIT_WNOWAIT 0x01000000
#define WAIT_PEEK (WAIT_NOEXIT | WAIT_WNOWAIT)

static void wake_peek_waiters_locked(task_t *leader, task_t *child)
{
    task_t *t = task_list_head;
    if (!t)
        return;
    do
    {
        if (task_vm_owner(t) == leader && t->state == TASK_BLOCKED && t->waiting_on_pid &&
            (t->wait_options & WAIT_PEEK) && wait_pid_matches(t, child, t->wait_pid_target))
            task_make_ready_locked(t);
        t = t->next;
    } while (t != task_list_head);
}

static task_t *find_group_waiter_locked(task_t *leader, task_t *child)
{
    task_t *t = task_list_head;
    if (!t)
        return NULL;
    do
    {
        if (task_vm_owner(t) == leader && t->state != TASK_DEAD && t->waiting_on_pid &&
            !(t->wait_options & WAIT_PEEK) && wait_pid_matches(t, child, t->wait_pid_target))
            return t;
        t = t->next;
    } while (t != task_list_head);
    return NULL;
}

static void kill_group_locked(task_t *src)
{
    task_t *leader = task_vm_owner(src);
    if (src->is_thread)
    {
        leader->exit_code = src->exit_code;
        leader->term_sig = src->term_sig;
    }
    src->group_killed = 1;
    if (!task_list_head)
        return;
    task_t *t = task_list_head;
    do
    {
        if ((t == leader || (t->is_thread && t->group_leader == leader)) && t != src)
        {
            t->group_killed = 1;
            if (t->state != TASK_DEAD)
                t->state = TASK_DEAD;
        }
        t = t->next;
    } while (t != task_list_head);
}

static void reap_free_task(task_t *iter)
{
    if (iter->is_thread)
    {
        if (iter->kernel_stack)
            free_task_kernel_stack(iter->kernel_stack);
        kfree(iter);
        return;
    }
    if (iter->fd_table)
    {
        fd_table_free(iter->fd_table);
        iter->fd_table = NULL;
    }
    socket_close_owned_by(iter->pid);
    if (iter->kernel_stack)
    {
        free_task_kernel_stack(iter->kernel_stack);
    }

    if (!iter->is_kernel_task && iter->pml4 && iter->pml4 != get_kernel_pml4())
        syscall_release_special_user_mappings(iter->pml4);

    if (!iter->is_kernel_task && iter->owns_user_pages)
    {
        free_user_pages(iter->pml4);
    }
    else if (iter->user_stack && !iter->is_kernel_task)
    {

        uint64_t lo = iter->user_stack - USER_STACK_GROW_MAX;
        uint64_t hi = iter->user_stack + USER_STACK_SIZE;
        vm_unmap_range(iter->pml4, lo, (hi - lo) / PAGE_SIZE);
    }

    if (!iter->is_kernel_task && iter->pml4 && iter->pml4 != get_kernel_pml4())
    {
        free_page_directory(iter->pml4);
    }
    kfree(iter);
}

void sched_reap_drain(void)
{
    if (!reap_pending && !zombie_fds_count)
        return;
    while (zombie_fds_count)
    {
        uint64_t zflags = spinlock_acquire_irqsave(&sched_lock);
        fd_table_t *table = zombie_fds_count ? zombie_fds[--zombie_fds_count] : NULL;
        spinlock_release_irqrestore(&sched_lock, zflags);
        if (table)
            fd_table_free(table);
    }
    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    task_t *list = reap_pending;
    reap_pending = NULL;
    spinlock_release_irqrestore(&sched_lock, rflags);
    while (list)
    {
        task_t *next = list->next;
        reap_free_task(list);
        list = next;
    }
}

static void reap_dead_tasks(void)
{
    if (!task_list_head)
        return;

    task_t *iter = task_list_head;
    task_t *prev = NULL;
    task_t *start = task_list_head;

    do
    {
        task_t *next = iter->next;

        if (iter->state == TASK_DEAD && iter->running_cpu < 0 &&
            !task_is_switching_from_locked(iter))
        {
            ft_release(iter->pid);
            if (!iter->clean_exit && !iter->group_killed && (iter->is_thread || iter->group_threads > 0))
                kill_group_locked(iter);
            if (!iter->is_thread && iter->group_threads > 0)
            {
                prev = iter;
                iter = next;
                continue;
            }
            if (iter->is_thread && iter->group_leader)
                iter->group_leader->group_threads--;
            if (!iter->is_thread && iter->fd_table && zombie_fds_count < ZOMBIE_FDS_MAX)
            {
                zombie_fds[zombie_fds_count++] = iter->fd_table;
                iter->fd_table = NULL;
            }
            task_t *parent = NULL;
            if (iter->parent_pid != TASK_NO_PARENT)
                parent = find_task_by_pid_locked(iter->parent_pid);

            if (parent && parent->state != TASK_DEAD && !iter->is_thread && !iter->chld_notified)
            {
                iter->chld_notified = 1;
                notify_parent_sigchld_locked(parent);
                wake_peek_waiters_locked(parent, iter);
            }

            if (parent && parent->state != TASK_DEAD && !iter->wait_collected)
            {
                task_t *waiter = find_group_waiter_locked(parent, iter);
                if (waiter)
                {
                    waiter->wait_status = task_wait_status(iter);
                    waiter->wait_result_pid = (pid_t)iter->pid;
                    waiter->wait_pid_target = -1;
                    waiter->waiting_on_pid = 0;
                    if (waiter->state == TASK_BLOCKED)
                        task_make_ready_locked(waiter);
                    iter->wait_collected = 1;
                }

                if (!iter->wait_collected)
                {
                    prev = iter;
                    iter = next;
                    continue;
                }
            }
            else
            {
                iter->wait_collected = 1;
            }

            if (iter == task_list_head)
            {
                if (task_list_head->next == task_list_head)
                {
                    task_list_head = NULL;
                    if (task_count > 0)
                        task_count--;
                    reap_push_pending_locked(iter);
                    return;
                }
                task_list_head = next;

                task_t *last = task_list_head;
                while (last->next != iter)
                    last = last->next;
                last->next = task_list_head;

                if (task_count > 0)
                    task_count--;
                reap_push_pending_locked(iter);
                iter = task_list_head;
                start = task_list_head;
                continue;
            }

            if (prev)
                prev->next = next;

            if (task_count > 0)
                task_count--;
            reap_push_pending_locked(iter);
            iter = next;
            continue;
        }

        prev = iter;
        iter = next;
    } while (iter != start);
}

static task_t *find_next_task_locked(uint32_t cpu_index, int allow_idle_task)
{
    if (!task_list_head)
        return NULL;

    task_t *current = sched_current_task_for_cpu(cpu_index);
    task_t *start = current && current->next ? current->next : task_list_head;
    task_t *iter = start;

    do
    {
        if (iter->state == TASK_READY &&
            (allow_idle_task || !iter->is_idle_task) &&
            (iter->pinned_cpu < 0 || iter->pinned_cpu == (int32_t)cpu_index) &&
            (iter->running_cpu < 0 || iter->running_cpu == (int32_t)cpu_index) &&

            (iter->pinned_cpu >= 0 || !task_is_switching_from_locked(iter)))
        {
            return iter;
        }
        iter = iter->next;
    } while (iter != start);

    return NULL;
}

static void itimer_fire_locked(task_t *t, uint64_t now)
{
    t->itimer_next = t->itimer_interval ? now + t->itimer_interval : 0;
    if (t->sighandlers[SIGALRM].handler == SIG_IGN)
        return;
    __atomic_fetch_or(&t->sig_pending, 1ull << SIGALRM, __ATOMIC_ACQ_REL);
    if (!(t->sig_mask & (1ull << SIGALRM)) && t->state == TASK_BLOCKED && !t->stopped)
        task_make_ready_locked(t);
}

static void wake_sleepers_locked(void)
{
    if (!task_list_head)
        return;

    uint64_t now = sched_now_ticks();
    task_t *iter = task_list_head;
    do
    {
        if (iter->state == TASK_BLOCKED && iter->sleeping &&
            (int64_t)(now - iter->wake_tick) >= 0)
            task_make_ready_locked(iter);
        if (iter->itimer_next && iter->state != TASK_DEAD &&
            (int64_t)(now - iter->itimer_next) >= 0)
            itimer_fire_locked(iter, now);
        iter = iter->next;
    } while (iter != task_list_head);
}

static task_t *get_next_task_locked(uint32_t cpu_index)
{
    wake_sleepers_locked();
    task_t *task = find_next_task_locked(cpu_index, 0);
    if (task)
        return task;

    return find_next_task_locked(cpu_index, 1);
}

static void sched_switch_locked(sched_cpu_state_t *cpu_state, task_t *old_task, task_t *new_task, uint32_t cpu_index, uint64_t rflags, registers_t *save_regs)
{
    new_task->state = TASK_RUNNING;
    new_task->running_cpu = (int32_t)cpu_index;
    new_task->last_cpu = (int32_t)cpu_index;

    new_task->time_slice_remaining = new_task->is_idle_task ? 1 : task_slice(new_task);

    tss_t *tss = gdt_get_tss(cpu_index);
    if (tss)
        tss->rsp0 = new_task->kernel_stack + TASK_STACK_SIZE;

    page_table_t *active_pml4 = cpu_state->active_pml4 ? cpu_state->active_pml4 : get_kernel_pml4();
    if (new_task->pml4 != active_pml4)
        switch_page_directory(new_task->pml4);

    cpu_state->active_pml4 = new_task->pml4;
    cpu_state->current_task = new_task;
    cpu_state->switching_from = (old_task && old_task != new_task) ? old_task : NULL;

    if (!new_task->is_kernel_task && (new_task->regs.cs & 3))
        syscall_prepare_user_return(new_task->user_gs_base);
    else if (!new_task->is_kernel_task)
        syscall_prepare_sysret_return(new_task->user_gs_base);

    if (old_task && old_task != new_task)
        fpu_save_state(old_task->fpu_state);
    fpu_restore_state(new_task->fpu_state);

    spinlock_release_noirq(&sched_lock);

    task_switch(save_regs, &new_task->regs);

    if (rflags & 0x200)
        __asm__ volatile("sti" ::: "memory");
}

void sched_yield(void)
{
    if (!scheduler_enabled)
        return;

    uint32_t cpu_index = smp_current_cpu_index();
    sched_cpu_state_t *cpu_state = sched_get_cpu_state(cpu_index);
    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);

    if (cpu_state->switching_from && cpu_state->switching_from != cpu_state->current_task)
        cpu_state->switching_from = NULL;

    reap_dead_tasks();

    task_t *old_task = cpu_state->current_task;
    if (old_task && old_task->state == TASK_RUNNING)
    {
        old_task->state = TASK_READY;
        old_task->running_cpu = -1;
        old_task->time_slice_remaining = task_slice(old_task);
    }
    else if (old_task && old_task->state != TASK_DEAD &&
             old_task->running_cpu == (int32_t)cpu_index)
    {
        old_task->running_cpu = -1;
    }

    task_t *new_task = get_next_task_locked(cpu_index);

    if (!new_task)
    {
        if (old_task && old_task->state == TASK_DEAD)
        {
            spinlock_release_irqrestore(&sched_lock, rflags);
            for (;;)
                __asm__ volatile("sti; hlt" ::: "memory");
        }
        if (old_task && old_task->state == TASK_READY)
        {
            old_task->state = TASK_RUNNING;
            old_task->running_cpu = (int32_t)cpu_index;
        }
        spinlock_release_irqrestore(&sched_lock, rflags);
        return;
    }

    if (new_task == old_task)
    {
        old_task->state = TASK_RUNNING;
        old_task->running_cpu = (int32_t)cpu_index;
        spinlock_release_irqrestore(&sched_lock, rflags);
        return;
    }
    if (old_task && old_task->state == TASK_DEAD &&
        old_task->running_cpu == (int32_t)cpu_index)
    {
        old_task->running_cpu = -1;
    }
    sched_switch_locked(cpu_state, old_task, new_task, cpu_index, rflags,
                        old_task ? &old_task->regs : &cpu_state->bootstrap_regs);
}

void sched_sleep_ms(uint32_t ms)
{
    sched_reap_drain();
    task_t *cur = sched_current_task();
    if (!cur || !scheduler_enabled)
    {
        sleep_ms(ms);
        return;
    }

    uint64_t ticks = ((uint64_t)ms * SCHED_HZ + 999) / 1000;
    if (ticks == 0)
    {
        sched_yield();
        return;
    }

    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    cur->wake_tick = sched_now_ticks() + ticks;
    cur->sleeping = 1;
    cur->wait_chan = NULL;
    cur->state = TASK_BLOCKED;
    spinlock_release_irqrestore(&sched_lock, rflags);

    sched_yield();
    cur->sleeping = 0;
}

uint32_t sched_io_seq(void)
{
    return __atomic_load_n(&io_seq, __ATOMIC_SEQ_CST);
}

void sched_wait_io(uint32_t seq, uint32_t timeout_ms)
{
    task_t *cur = sched_current_task();
    if (!cur || !scheduler_enabled)
    {
        sleep_ms(timeout_ms ? 1 : 0);
        return;
    }
    sched_reap_drain();

    uint64_t ticks = ((uint64_t)timeout_ms * SCHED_HZ + 999) / 1000;
    if (ticks == 0)
        ticks = 1;

    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    __atomic_add_fetch(&io_waiters, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&io_seq, __ATOMIC_SEQ_CST) != seq)
    {
        __atomic_sub_fetch(&io_waiters, 1, __ATOMIC_SEQ_CST);
        spinlock_release_irqrestore(&sched_lock, rflags);
        return;
    }
    cur->wake_tick = sched_now_ticks() + ticks;
    cur->sleeping = 1;
    cur->wait_chan = IO_CHAN;
    cur->state = TASK_BLOCKED;
    spinlock_release_irqrestore(&sched_lock, rflags);

    sched_yield();

    rflags = spinlock_acquire_irqsave(&sched_lock);
    cur->sleeping = 0;
    cur->wait_chan = NULL;
    spinlock_release_irqrestore(&sched_lock, rflags);
    __atomic_sub_fetch(&io_waiters, 1, __ATOMIC_SEQ_CST);
}

void sched_wake_io(void)
{
    __atomic_add_fetch(&io_seq, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&io_waiters, __ATOMIC_SEQ_CST) == 0)
        return;

    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    if (task_list_head)
    {
        task_t *iter = task_list_head;
        do
        {
            if (iter->state == TASK_BLOCKED && iter->wait_chan == IO_CHAN)
                task_make_ready_locked(iter);
            iter = iter->next;
        } while (iter != task_list_head);
    }
    spinlock_release_irqrestore(&sched_lock, rflags);
}

void sched_backoff(int *spins)
{
    if (!spins || (*spins)++ < 2)
    {
        sched_yield();
        return;
    }
    sched_sleep_ms(5);
}

static void wake_parent_for_stop_locked(task_t *t)
{
    task_t *p = task_list_head;
    if (!p)
        return;
    do
    {
        if (p->pid == t->parent_pid)
            notify_parent_sigchld_locked(p);
        if (task_vm_owner(p) && task_vm_owner(p)->pid == t->parent_pid &&
            p->waiting_on_pid && p->state == TASK_BLOCKED)
            task_make_ready_locked(p);
        p = p->next;
    } while (p != task_list_head);
}

void sched_stop_current(void)
{
    task_t *cur = sched_current_task();
    if (!cur)
        return;
    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    cur->stop_reported = 0;
    cur->stopped = 1;
    wake_parent_for_stop_locked(cur);
    cur->sleeping = 0;
    cur->wait_chan = NULL;
    cur->state = TASK_BLOCKED;
    spinlock_release_irqrestore(&sched_lock, rflags);
    sched_yield();
}

void sched_abort_current(int exit_code)
{
    task_t *current = sched_current_task();
    if (current)
    {
        uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
        current->exit_code = exit_code;
        current->state = TASK_DEAD;
        spinlock_release_irqrestore(&sched_lock, rflags);
    }

    for (;;)
    {
        sched_yield();
        __asm__ volatile("sti; hlt" ::: "memory");
    }
}

void sched_abort_signal(int sig)
{
    task_t *current = sched_current_task();
    if (current)
    {
        uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
        current->exit_code = sig;
        current->term_sig = sig;
        current->state = TASK_DEAD;
        spinlock_release_irqrestore(&sched_lock, rflags);
    }

    for (;;)
    {
        sched_yield();
        __asm__ volatile("sti; hlt" ::: "memory");
    }
}

#define LOAD_FSHIFT 11
#define LOAD_FIXED_1 (1 << LOAD_FSHIFT)
#define LOAD_EXP_1 1884
#define LOAD_EXP_5 2014
#define LOAD_EXP_15 2037
#define LOAD_FREQ_TICKS (SCHED_HZ * 5)
#define SI_LOAD_SHIFT_K 16

static uint64_t avenrun[3];

static uint64_t load_calc(uint64_t load, uint64_t exp, uint64_t active)
{
    load *= exp;
    load += active * (LOAD_FIXED_1 - exp);
    return load >> LOAD_FSHIFT;
}

static void sched_sample_load(void)
{
    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    uint64_t running = 0;
    task_t *t = task_list_head;
    if (t)
    {
        do
        {
            if (!t->is_idle_task && !t->stopped &&
                (t->state == TASK_READY || t->state == TASK_RUNNING))
                running++;
            t = t->next;
        } while (t != task_list_head);
    }
    spinlock_release_irqrestore(&sched_lock, rflags);

    uint64_t active = running * LOAD_FIXED_1;
    __atomic_store_n(&avenrun[0], load_calc(avenrun[0], LOAD_EXP_1, active), __ATOMIC_RELAXED);
    __atomic_store_n(&avenrun[1], load_calc(avenrun[1], LOAD_EXP_5, active), __ATOMIC_RELAXED);
    __atomic_store_n(&avenrun[2], load_calc(avenrun[2], LOAD_EXP_15, active), __ATOMIC_RELAXED);
}

void sched_loadavg(uint64_t out[3])
{
    for (int i = 0; i < 3; i++)
        out[i] = __atomic_load_n(&avenrun[i], __ATOMIC_RELAXED) << (SI_LOAD_SHIFT_K - LOAD_FSHIFT);
}

uint32_t sched_cpu_count(void)
{
    uint32_t n = smp_cpu_count();
    if (n == 0)
        n = 1;
    if (n > MAX_CPUS)
        n = MAX_CPUS;
    return n;
}

uint32_t sched_task_count(void)
{
    uint32_t count = 0;
    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    task_t *t = task_list_head;
    if (t)
    {
        do
        {
            if (t->state != TASK_DEAD && !t->is_idle_task)
                count++;
            t = t->next;
        } while (t != task_list_head);
    }
    spinlock_release_irqrestore(&sched_lock, rflags);
    return count;
}

static void sched_account_tick(uint32_t cpu_index, sched_cpu_state_t *st, task_t *cur, int user)
{
    st->total_ticks++;
    if (!cur->is_idle_task)
    {
        st->busy_ticks++;
        if (user)
        {
            st->user_ticks++;
            cur->utime++;
        }
        else
        {
            st->sys_ticks++;
            cur->stime++;
        }
    }

    if (cpu_index == smp_bsp_cpu_index())
    {
        uint64_t ticks = __atomic_add_fetch(&sched_ticks, 1, __ATOMIC_RELAXED);
        if ((ticks % LOAD_FREQ_TICKS) == 0)
            sched_sample_load();
    }

    if ((st->total_ticks % SCHED_HZ) == 0)
    {
        st->busy_pct = (uint32_t)(((st->busy_ticks - st->win_busy) * 100) / SCHED_HZ);
        st->win_busy = st->busy_ticks;
    }
}

void sched_cpu_times(uint32_t cpu, uint64_t *user, uint64_t *sys, uint64_t *idle)
{
    uint64_t u = 0, sy = 0, t = 0;
    if (cpu < MAX_CPUS)
    {
        u = sched_cpu_state[cpu].user_ticks;
        sy = sched_cpu_state[cpu].sys_ticks;
        t = sched_cpu_state[cpu].total_ticks;
    }
    if (user)
        *user = u;
    if (sys)
        *sys = sy;
    if (idle)
        *idle = t > u + sy ? t - u - sy : 0;
}

uint32_t sched_cpu_busy_pct(uint32_t cpu)
{
    if (cpu >= MAX_CPUS)
        return 0;
    return sched_cpu_state[cpu].busy_pct;
}

void sched_tick(registers_t *irq_regs)
{
    uint32_t tick_cpu = smp_current_cpu_index();
    sched_cpu_state_t *tick_state = sched_get_cpu_state(tick_cpu);
    task_t *current = tick_state->current_task;
    if (!scheduler_enabled || !current)
        return;

    sched_account_tick(tick_cpu, tick_state, current, irq_regs && (irq_regs->cs & 3) == 3);

    if (current->time_slice_remaining > 0)
        current->time_slice_remaining--;

    if (current->time_slice_remaining == 0)
    {
        if (!irq_regs || !current)
        {
            sched_yield();
            return;
        }

        if (!(irq_regs->cs & 3))
        {
            if (current->is_kernel_task)
            {
                sched_yield();
                return;
            }
            current->time_slice_remaining = task_slice(current);
            return;
        }

        if (current->is_kernel_task)
        {
            sched_yield();
            return;
        }

        uint32_t cpu_index = smp_current_cpu_index();
        sched_cpu_state_t *cpu_state = sched_get_cpu_state(cpu_index);
        uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);

        if (cpu_state->switching_from && cpu_state->switching_from != cpu_state->current_task)
            cpu_state->switching_from = NULL;

        reap_dead_tasks();

        current->regs = *irq_regs;

        if (current->state == TASK_RUNNING)
        {
            current->state = TASK_READY;
            current->running_cpu = -1;
            current->time_slice_remaining = task_slice(current);
        }

        task_t *new_task = get_next_task_locked(cpu_index);

        if (!new_task)
        {
            if (current->state == TASK_READY)
            {
                current->state = TASK_RUNNING;
                current->running_cpu = (int32_t)cpu_index;
            }
            spinlock_release_irqrestore(&sched_lock, rflags);
            return;
        }

        if (new_task == current)
        {
            current->state = TASK_RUNNING;
            current->running_cpu = (int32_t)cpu_index;
            spinlock_release_irqrestore(&sched_lock, rflags);
            return;
        }

        sched_switch_locked(cpu_state, current, new_task, cpu_index, rflags, &cpu_state->bootstrap_regs);
    }
}

task_t *sched_current_task(void)
{
    return sched_this_cpu_state()->current_task;
}

void sched_set_active_pml4(page_table_t *pml4)
{
    sched_this_cpu_state()->active_pml4 = pml4 ? pml4 : get_kernel_pml4();
}

task_t *sched_get_task_list(void)
{
    return task_list_head;
}

static char proc_state_char(task_t *t)
{
    if (t->state == TASK_DEAD)
        return 'Z';
    if (t->stopped)
        return 'T';
    if (t->state == TASK_RUNNING || t->state == TASK_READY)
        return 'R';
    return 'S';
}

void sched_pml4_barrier(void)
{
    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    spinlock_release_irqrestore(&sched_lock, rflags);
}

int sched_proc_snapshot(uint64_t pid, proc_snap_t *out)
{
    if (!out)
        return -1;
    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    if (!task_list_head)
    {
        spinlock_release_irqrestore(&sched_lock, rflags);
        return -1;
    }
    task_t *t = task_list_head;
    do
    {
        if (t->pid == pid && !t->is_thread && !t->is_idle_task)
        {
            memset(out, 0, sizeof(*out));
            out->pid = t->pid;
            out->ppid = t->parent_pid == TASK_NO_PARENT ? 0 : t->parent_pid;
            out->pgid = t->pgid;
            out->sid = t->sid;
            out->sig_pending = t->sig_pending;
            out->sig_mask = t->sig_mask;
            out->threads = 1 + (t->group_threads > 0 ? (uint32_t)t->group_threads : 0);
            out->cpu = t->running_cpu >= 0 ? (uint32_t)t->running_cpu : (t->last_cpu >= 0 ? (uint32_t)t->last_cpu : 0);
            out->kernel = t->is_kernel_task ? 1 : 0;
            out->state = proc_state_char(t);
            out->start_tick = t->start_tick;
            task_t *m = task_list_head;
            do
            {
                if (task_tgid(m) == t->pid)
                {
                    out->utime += m->utime;
                    out->stime += m->stime;
                }
                m = m->next;
            } while (m != task_list_head);
            strncpy(out->name, t->name, sizeof(out->name) - 1);
            strncpy(out->exe, t->exe, sizeof(out->exe) - 1);
            strncpy(out->cwd, t->cwd, sizeof(out->cwd) - 1);
            if (!t->is_kernel_task)
            {
                uint64_t mapped, resident;
                vm_count_user(t->pml4, &mapped, &resident);
                out->vsize = mapped * PAGE_SIZE;
                out->rss = resident * PAGE_SIZE;
            }
            int pos = 0;
            if (t->argv && t->argc > 0)
            {
                for (int i = 0; i < t->argc && t->argv[i]; i++)
                {
                    int n = (int)strlen(t->argv[i]);
                    if (pos + n + 1 >= (int)sizeof(out->cmdline))
                        break;
                    memcpy(out->cmdline + pos, t->argv[i], (size_t)n);
                    pos += n;
                    out->cmdline[pos++] = '\0';
                }
            }
            out->cmdlen = pos;
            spinlock_release_irqrestore(&sched_lock, rflags);
            return 0;
        }
        t = t->next;
    } while (t != task_list_head);
    spinlock_release_irqrestore(&sched_lock, rflags);
    return -1;
}

uint32_t sched_proc_list(uint64_t *pids, uint32_t max)
{
    if (!pids || max == 0)
        return 0;
    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    if (!task_list_head)
    {
        spinlock_release_irqrestore(&sched_lock, rflags);
        return 0;
    }
    uint32_t n = 0;
    task_t *t = task_list_head;
    do
    {
        if (!t->is_thread && !t->is_idle_task && n < max)
        {
            uint32_t i = n++;
            while (i > 0 && pids[i - 1] > t->pid)
            {
                pids[i] = pids[i - 1];
                i--;
            }
            pids[i] = t->pid;
        }
        t = t->next;
    } while (t != task_list_head);
    spinlock_release_irqrestore(&sched_lock, rflags);
    return n;
}

uint32_t sched_list_tasks(task_info_t *infos, uint32_t max_count)
{
    if (!infos || max_count == 0)
        return 0;

    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    if (!task_list_head)
    {
        spinlock_release_irqrestore(&sched_lock, rflags);
        return 0;
    }

    uint32_t count = 0;
    task_t *iter = task_list_head;
    do
    {
        if (count >= max_count)
            break;

        if (iter->state != TASK_DEAD)
        {
            infos[count].pid = iter->pid;
            strncpy(infos[count].name, iter->name, sizeof(infos[count].name) - 1);
            infos[count].name[sizeof(infos[count].name) - 1] = '\0';
            count++;
        }

        iter = iter->next;
    } while (iter != task_list_head);

    spinlock_release_irqrestore(&sched_lock, rflags);
    return count;
}

int sched_futex_wait(volatile uint32_t *uaddr, uint32_t expected, int64_t timeout_ms)
{
    if (!uaddr)
        return -22;

    if (__atomic_load_n(uaddr, __ATOMIC_SEQ_CST) != expected)
        return -11;

    task_t *current = sched_current_task();
    if (!current)
        return -22;

    if (timeout_ms == 0)
        return -110;

    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    if (__atomic_load_n(uaddr, __ATOMIC_SEQ_CST) != expected)
    {
        spinlock_release_irqrestore(&sched_lock, rflags);
        return -11;
    }

    current->futex_wait_addr = (uint64_t)(uintptr_t)uaddr;
    current->futex_pml4 = current->pml4;
    current->futex_woken = 0;
    uint64_t deadline = 0;
    if (timeout_ms > 0)
    {
        uint64_t t = ((uint64_t)timeout_ms * SCHED_HZ + 999) / 1000;
        if (!t)
            t = 1;
        current->wake_tick = sched_now_ticks() + t;
        deadline = current->wake_tick;
        current->sleeping = 1;
    }
    current->state = TASK_BLOCKED;
    spinlock_release_irqrestore(&sched_lock, rflags);

    sched_yield();

    rflags = spinlock_acquire_irqsave(&sched_lock);
    int was_woken = current->futex_woken;
    int still_waiting = current->futex_wait_addr != 0;
    current->futex_wait_addr = 0;
    current->futex_pml4 = NULL;
    current->futex_woken = 0;
    current->sleeping = 0;
    spinlock_release_irqrestore(&sched_lock, rflags);

    if (was_woken)
        return 0;
    if (timeout_ms > 0 && still_waiting && sched_now_ticks() >= deadline)
        return -110;
    return -4;
}

uint32_t sched_futex_wake(volatile uint32_t *uaddr, uint32_t count)
{
    if (!uaddr || count == 0)
        return 0;

    task_t *self = sched_current_task();
    void *key_pml4 = self ? (void *)self->pml4 : NULL;
    uint64_t wake_addr = (uint64_t)(uintptr_t)uaddr;
    uint64_t rflags = spinlock_acquire_irqsave(&sched_lock);
    if (!task_list_head)
    {
        spinlock_release_irqrestore(&sched_lock, rflags);
        return 0;
    }

    uint32_t woken = 0;
    task_t *iter = task_list_head;
    do
    {
        if (iter->state == TASK_BLOCKED && iter->futex_wait_addr == wake_addr &&
            iter->futex_pml4 == key_pml4)
        {
            iter->futex_woken = 1;
            iter->futex_wait_addr = 0;
            task_make_ready_locked(iter);
            kick_idle_cpu();
            woken++;
            if (woken >= count)
                break;
        }

        iter = iter->next;
    } while (iter != task_list_head);

    spinlock_release_irqrestore(&sched_lock, rflags);
    return woken;
}

int sched_kill(uint64_t pid)
{
    if (!task_list_head)
        return -1;

    spinlock_acquire(&sched_lock);

    task_t *t = task_list_head;
    do
    {
        if (t->pid == pid)
        {
            if (t->state == TASK_DEAD)
            {
                spinlock_release(&sched_lock);
                return -1;
            }
            t->state = TASK_DEAD;
            spinlock_release(&sched_lock);
            if (t == sched_current_task())
                sched_yield();
            return 0;
        }
        t = t->next;
    } while (t != task_list_head);

    spinlock_release(&sched_lock);
    return -1;
}

static int write_wait_status(task_t *task, int *status_ptr, int value)
{
    if (!status_ptr)
        return 0;
    if (!task || !task->pml4)
        return -1;

    uint64_t uaddr = (uint64_t)status_ptr;
    uint64_t page0 = uaddr & ~(uint64_t)(PAGE_SIZE - 1);
    uint64_t off0 = uaddr & (PAGE_SIZE - 1);
    uint64_t phys0 = vm_user_phys(task->pml4, page0, 1);
    if (!phys0)
        return -1;

    uint8_t bytes[sizeof(int)];
    memcpy(bytes, &value, sizeof(int));

    uint8_t *dst0 = (uint8_t *)(phys0 + KERNEL_VIRT_OFFSET + off0);
    size_t first = PAGE_SIZE - off0;
    if (first >= sizeof(int))
    {
        memcpy(dst0, bytes, sizeof(int));
        return 0;
    }

    memcpy(dst0, bytes, first);

    uint64_t page1 = page0 + PAGE_SIZE;
    uint64_t phys1 = vm_user_phys(task->pml4, page1, 1);
    if (!phys1)
        return -1;

    uint8_t *dst1 = (uint8_t *)(phys1 + KERNEL_VIRT_OFFSET);
    memcpy(dst1, bytes + first, sizeof(int) - first);
    return 0;
}

int sched_wait_pid(int64_t pid, int *status, int options)
{
    task_t *current = sched_current_task();
    if (!current)
        return -1;
    if (write_wait_status(current, status, 0) < 0)
        return -14;

    for (;;)
    {
        spinlock_acquire(&sched_lock);

        if (!task_list_head)
        {
            spinlock_release(&sched_lock);
            return -10;
        }

        task_t *dead_match = NULL;
        task_t *stopped_match = NULL;
        int has_child_match = 0;

        task_t *iter = task_list_head;
        do
        {
            if (iter == current)
            {
                iter = iter->next;
                continue;
            }

            if (iter->is_thread || iter->wait_collected || iter->parent_pid != task_tgid(current))
            {
                iter = iter->next;
                continue;
            }

            if (!wait_pid_matches(current, iter, pid))
            {
                iter = iter->next;
                continue;
            }

            if ((options & WAIT_NOEXIT) && iter->state == TASK_DEAD)
            {
                iter = iter->next;
                continue;
            }

            has_child_match = 1;
            if (!(options & WAIT_NOEXIT) && iter->state == TASK_DEAD && iter->group_threads == 0)
            {
                dead_match = iter;
                break;
            }
            if ((options & WAIT_WSTOPPED) && iter->stopped && !iter->stop_reported && !stopped_match)
                stopped_match = iter;

            iter = iter->next;
        } while (iter != task_list_head);

        if (dead_match)
        {
            if (!(options & WAIT_WNOWAIT))
                dead_match->wait_collected = 1;
            current->wait_status = task_wait_status(dead_match);
            current->wait_result_pid = (pid_t)dead_match->pid;
            current->wait_pid_target = -1;
            current->waiting_on_pid = 0;

            int ret = (int)dead_match->pid;
            int st = current->wait_status;
            spinlock_release(&sched_lock);

            if (write_wait_status(current, status, st) < 0)
                return -14;
            return ret;
        }

        if (stopped_match)
        {
            if (!(options & WAIT_WNOWAIT))
                stopped_match->stop_reported = 1;
            current->wait_pid_target = -1;
            current->waiting_on_pid = 0;
            int stop_ret = (int)stopped_match->pid;
            int stop_st = 0x7f | (SIGTSTP << 8);
            spinlock_release(&sched_lock);
            if (write_wait_status(current, status, stop_st) < 0)
                return -14;
            return stop_ret;
        }

        if (!has_child_match)
        {
            current->wait_pid_target = -1;
            current->wait_result_pid = -1;
            current->waiting_on_pid = 0;
            spinlock_release(&sched_lock);
            return -10;
        }

        current->wait_pid_target = pid;
        current->wait_result_pid = -1;
        current->wait_status = 0;
        current->wait_options = options;
        current->waiting_on_pid = 1;

        if (options & WAIT_WNOHANG)
        {
            current->waiting_on_pid = 0;
            spinlock_release(&sched_lock);
            return 0;
        }

        current->state = TASK_BLOCKED;

        spinlock_release(&sched_lock);
        sched_yield();

        spinlock_acquire(&sched_lock);
        if (current->wait_result_pid >= 0)
        {
            int ret = (int)current->wait_result_pid;
            int st = current->wait_status;
            current->wait_result_pid = -1;
            current->wait_pid_target = -1;
            current->waiting_on_pid = 0;
            spinlock_release(&sched_lock);

            if (write_wait_status(current, status, st) < 0)
                return -14;
            return ret;
        }
        spinlock_release(&sched_lock);
    }
}
typedef struct syscall_fork_frame
{
    uint64_t r15;
    uint64_t r14;
    uint64_t r13;
    uint64_t r12;
    uint64_t rbp;
    uint64_t rbx;
    uint64_t user_rflags;
    uint64_t user_rip;
    uint64_t user_rsp;
} syscall_fork_frame_t;

pid_t sched_fork(uint64_t syscall_frame_ptr)
{
    task_t *current = sched_current_task();
    sched_reap_drain();
    spinlock_acquire_raw(&process_lock);
    if (!current || syscall_frame_ptr == 0)
    {
        spinlock_release_raw(&process_lock);
        return -22;
    }

    task_t *parent = current;
    syscall_fork_frame_t *frame = (syscall_fork_frame_t *)syscall_frame_ptr;

    task_t *child = (task_t *)kmalloc(sizeof(task_t));
    if (!child)
    {
        spinlock_release_raw(&process_lock);
        serial_write_string("ZenOS: fork failed (out of memory)\n");
        return -12;
    }
    memset(child, 0, sizeof(task_t));

    child->parent_pid = task_vm_owner(parent)->pid;
    child->sched_policy = parent->sched_policy;
    child->nice = parent->nice;
    child->state = TASK_READY;
    child->time_slice_remaining = TIME_SLICE;
    child->stack_size = parent->stack_size;
    child->is_kernel_task = 0;
    child->owns_user_pages = 1;
    child->heap_brk = task_vm_owner(parent)->heap_brk;
    child->mmap_base = task_vm_owner(parent)->mmap_base;
    child->argc = parent->argc;
    child->argv = parent->argv;
    child->envp = parent->envp;
    child->exit_code = 0;
    child->term_sig = 0;
    child->chld_notified = 0;
    child->wait_status = 0;
    child->wait_pid_target = -1;
    child->wait_result_pid = -1;
    child->waiting_on_pid = 0;
    child->wait_collected = 0;
    child->userspace_faults = 0;
    child->last_userspace_fault = 0;
    child->pinned_cpu = -1;
    child->running_cpu = -1;
    child->last_cpu = -1;
    fpu_save_state(child->fpu_state);
    memcpy(child->sighandlers, parent->sighandlers, sizeof(parent->sighandlers));
    child->sig_pending = 0;
    child->itimer_next = 0;
    child->itimer_interval = 0;
    child->sig_mask = parent->sig_mask;
    child->sig_trampoline = parent->sig_trampoline;
    child->sas_sp = parent->sas_sp;
    child->sas_size = parent->sas_size;
    child->user_fs_base = parent->user_fs_base;
    child->user_gs_base = parent->user_gs_base;
    child->umask = task_vm_owner(parent)->umask;
    child->cred = task_vm_owner(parent)->cred;
    strncpy(child->cwd, parent->cwd, sizeof(child->cwd) - 1);
    child->cwd[sizeof(child->cwd) - 1] = '\0';

    strncpy(child->exe, parent->exe, sizeof(child->exe) - 1);
    strncpy(child->name, parent->name, 63);
    child->name[63] = '\0';

    child->pml4 = fork_clone_user_pml4(parent->pml4);
    if (!child->pml4)
    {
        kfree(child);
        spinlock_release_raw(&process_lock);
        serial_write_string("ZenOS: fork failed (out of memory)\n");
        return -12;
    }
    syscall_retain_special_user_mappings(child->pml4);

    child->kernel_stack = alloc_task_kernel_stack();
    if (!child->kernel_stack)
    {
        syscall_release_special_user_mappings(child->pml4);
        free_user_pages(child->pml4);
        free_page_directory(child->pml4);
        kfree(child);
        spinlock_release_raw(&process_lock);
        serial_write_string("ZenOS: fork failed (out of memory)\n");
        return -12;
    }

    child->fd_table = fd_table_clone(parent->fd_table);
    if (!child->fd_table)
    {
        free_task_kernel_stack(child->kernel_stack);
        syscall_release_special_user_mappings(child->pml4);
        free_user_pages(child->pml4);
        free_page_directory(child->pml4);
        kfree(child);
        spinlock_release_raw(&process_lock);
        serial_write_string("ZenOS: fork failed (out of memory)\n");
        return -12;
    }

    child->user_stack = parent->user_stack;

    child->regs = parent->regs;
    child->regs.rax = 0;
    child->regs.rbx = frame->rbx;
    child->regs.rbp = frame->rbp;
    child->regs.r12 = frame->r12;
    child->regs.r13 = frame->r13;
    child->regs.r14 = frame->r14;
    child->regs.r15 = frame->r15;
    child->regs.rip = frame->user_rip;
    child->regs.userrsp = frame->user_rsp;
    child->regs.rflags = frame->user_rflags;
    child->regs.cs = 0x23;
    child->regs.ss = 0x1B;
    child->regs.ds = 0x1B;

    spinlock_acquire(&sched_lock);
    if (task_count >= MAX_TASKS)
    {
        spinlock_release(&sched_lock);
        fd_table_free(child->fd_table);
        free_task_kernel_stack(child->kernel_stack);
        syscall_release_special_user_mappings(child->pml4);
        free_user_pages(child->pml4);
        free_page_directory(child->pml4);
        kfree(child);
        spinlock_release_raw(&process_lock);
        serial_write_string("ZenOS: fork failed (task limit)\n");
        return -11;
    }

    child->pinned_cpu = sched_pick_user_cpu_locked();
    child->pid = next_pid++;
    insert_task_locked(child);
    task_count++;

    pid_t child_pid = (pid_t)child->pid;
    spinlock_release(&sched_lock);
    spinlock_release_raw(&process_lock);

    return child_pid;
}

void sched_kill_other_threads(task_t *self)
{
    uint64_t fl = spinlock_acquire_irqsave(&sched_lock);
    if (task_list_head)
    {
        task_t *t = task_list_head;
        do
        {
            if (t->is_thread && t->group_leader == self && t != self)
            {
                t->group_killed = 1;
                t->state = TASK_DEAD;
            }
            t = t->next;
        } while (t != task_list_head);
    }
    spinlock_release_irqrestore(&sched_lock, fl);
}

pid_t sched_clone_thread(uint64_t entry, uint64_t stack, uint64_t tcb)
{
    task_t *current = sched_current_task();
    sched_reap_drain();
    if (!current || current->is_kernel_task || !entry || !stack)
        return -22;

    spinlock_acquire_raw(&process_lock);
    task_t *leader = task_vm_owner(current);

    task_t *child = (task_t *)kmalloc(sizeof(task_t));
    if (!child)
    {
        spinlock_release_raw(&process_lock);
        return -12;
    }
    memset(child, 0, sizeof(task_t));

    child->is_thread = 1;
    child->group_leader = leader;
    child->tgid = leader->pid;
    child->sched_policy = sched_current_task()->sched_policy;
    child->nice = sched_current_task()->nice;
    child->parent_pid = leader->parent_pid;
    child->state = TASK_READY;
    child->time_slice_remaining = TIME_SLICE;
    child->stack_size = current->stack_size;
    child->is_kernel_task = 0;
    child->owns_user_pages = 0;
    child->pml4 = leader->pml4;
    child->fd_table = leader->fd_table;
    child->argc = leader->argc;
    child->argv = leader->argv;
    child->envp = leader->envp;
    child->term_sig = 0;
    child->chld_notified = 0;
    child->wait_pid_target = -1;
    child->wait_result_pid = -1;
    child->wait_collected = 1;
    child->pgid = leader->pgid;
    child->sid = leader->sid;
    child->pinned_cpu = -1;
    child->running_cpu = -1;
    child->last_cpu = -1;
    fpu_save_state(child->fpu_state);
    memcpy(child->sighandlers, current->sighandlers, sizeof(current->sighandlers));
    child->sig_pending = 0;
    child->itimer_next = 0;
    child->itimer_interval = 0;
    child->sig_mask = current->sig_mask;
    child->sig_trampoline = current->sig_trampoline;
    child->sas_sp = 0;
    child->sas_size = 0;
    child->user_fs_base = tcb;
    child->user_gs_base = current->user_gs_base;
    strncpy(child->cwd, current->cwd, sizeof(child->cwd) - 1);
    child->cwd[sizeof(child->cwd) - 1] = '\0';
    strncpy(child->exe, current->exe, sizeof(child->exe) - 1);
    strncpy(child->name, current->name, 63);
    child->name[63] = '\0';

    child->kernel_stack = alloc_task_kernel_stack();
    if (!child->kernel_stack)
    {
        kfree(child);
        spinlock_release_raw(&process_lock);
        return -12;
    }

    child->regs = current->regs;
    child->regs.rax = 0;
    child->regs.rbx = 0;
    child->regs.rbp = 0;
    child->regs.rdi = 0;
    child->regs.rsi = 0;
    child->regs.rdx = 0;
    child->regs.rcx = 0;
    child->regs.r12 = 0;
    child->regs.r13 = 0;
    child->regs.r14 = 0;
    child->regs.r15 = 0;
    child->regs.rip = entry;
    child->regs.userrsp = stack;
    child->regs.rflags = 0x202;
    child->regs.cs = 0x23;
    child->regs.ss = 0x1B;
    child->regs.ds = 0x1B;

    spinlock_acquire(&sched_lock);
    if (task_count >= MAX_TASKS)
    {
        spinlock_release(&sched_lock);
        free_task_kernel_stack(child->kernel_stack);
        kfree(child);
        spinlock_release_raw(&process_lock);
        return -11;
    }

    child->pinned_cpu = sched_pick_user_cpu_locked();
    child->pid = next_pid++;
    insert_task_locked(child);
    task_count++;
    leader->group_threads++;

    pid_t tid = (pid_t)child->pid;
    spinlock_release(&sched_lock);
    spinlock_release_raw(&process_lock);
    return tid;
}

static int sig_default_ignored(int sig)
{
    return sig == SIGCHLD || sig == SIGCONT || sig == SIGURG || sig == SIGWINCH;
}

static int sig_default_stops(int sig)
{
    return sig == SIGSTOP || sig == SIGTSTP || sig == SIGTTIN || sig == SIGTTOU;
}

void sched_cpu_usage(int thread_only, uint64_t *utime, uint64_t *stime)
{
    *utime = 0;
    *stime = 0;
    task_t *cur = sched_current_task();
    if (!cur)
        return;
    if (thread_only)
    {
        *utime = cur->utime;
        *stime = cur->stime;
        return;
    }
    spinlock_acquire(&sched_lock);
    task_t *t = task_list_head;
    do
    {
        if (task_tgid(t) == task_tgid(cur))
        {
            *utime += t->utime;
            *stime += t->stime;
        }
        t = t->next;
    } while (t != task_list_head);
    spinlock_release(&sched_lock);
}

int sched_signal(uint64_t pid, int sig)
{
    if (sig < 0 || sig >= NSIG)
        return -1;
    if (!task_list_head)
        return -1;

    spinlock_acquire(&sched_lock);

    task_t *t = task_list_head;
    do
    {
        if (t->pid == pid)
        {
            if (t->is_kernel_task || t->is_idle_task)
            {
                spinlock_release(&sched_lock);
                return -2;
            }
            if (t->state == TASK_DEAD || sig == 0)
            {
                spinlock_release(&sched_lock);
                return 0;
            }

            int is_self = (t == sched_current_task());
            zen_sigaction_t *sa = &t->sighandlers[sig];
            int unmasked = !(t->sig_mask & (1ull << sig));

            if (sig == SIGKILL)
            {
                t->exit_code = SIGKILL;
                t->term_sig = SIGKILL;
                t->stopped = 0;
                t->state = TASK_DEAD;
                spinlock_release(&sched_lock);
                if (is_self)
                    sched_yield();
                return 0;
            }

            if (sig == SIGCONT)
            {
                t->sig_pending &= ~((1ull << SIGSTOP) | (1ull << SIGTSTP) | (1ull << SIGTTIN) | (1ull << SIGTTOU));
                int was_stopped = t->stopped;
                t->stopped = 0;
                if (was_stopped && t->state == TASK_BLOCKED && !t->sleeping &&
                    !t->futex_wait_addr && !t->waiting_on_pid)
                    t->state = TASK_READY;
                if (sa->handler != SIG_DFL && sa->handler != SIG_IGN && sa->handler != 0)
                {
                    t->sig_pending |= (1ull << sig);
                    if (t->state == TASK_BLOCKED && !t->stopped)
                        task_make_ready_locked(t);
                }
                spinlock_release(&sched_lock);
                return 0;
            }

            int dfl = (sa->handler == SIG_DFL || sa->handler == 0);

            if (sig == SIGSTOP || (dfl && sig_default_stops(sig) && unmasked))
            {
                t->stop_reported = 0;
                t->stopped = 1;
                if (t->state != TASK_BLOCKED)
                    t->state = TASK_BLOCKED;
                wake_parent_for_stop_locked(t);
                spinlock_release(&sched_lock);
                if (is_self)
                    sched_yield();
                return 0;
            }

            if (unmasked && (sa->handler == SIG_IGN || (dfl && sig_default_ignored(sig))))
            {
                spinlock_release(&sched_lock);
                return 0;
            }

            if (dfl && unmasked && !t->is_kernel_task)
            {
                t->exit_code = sig;
                t->term_sig = sig;
                t->stopped = 0;
                t->state = TASK_DEAD;
                spinlock_release(&sched_lock);
                if (is_self)
                    sched_yield();
                return 0;
            }

            t->sig_pending |= (1ull << sig);
            if (unmasked && t->state == TASK_BLOCKED && !t->stopped)
                task_make_ready_locked(t);
            spinlock_release(&sched_lock);
            return 0;
        }
        t = t->next;
    } while (t != task_list_head);

    spinlock_release(&sched_lock);
    return -1;
}

int sched_signal_pgrp(uint64_t pgid, int sig)
{
    uint64_t pids[64];
    int n = 0;
    if (!task_list_head)
        return -1;
    task_t *cur = sched_current_task();
    uint64_t self_pid = cur ? cur->pid : (uint64_t)-1;
    int self_in_group = 0;

    spinlock_acquire(&sched_lock);
    task_t *t = task_list_head;
    do
    {
        if (t->pgid == pgid && t->state != TASK_DEAD && !t->is_kernel_task && !t->is_idle_task)
        {
            if (t->pid == self_pid)
                self_in_group = 1;
            else if (n < 64)
                pids[n++] = t->pid;
        }
        t = t->next;
    } while (t != task_list_head);
    spinlock_release(&sched_lock);

    int sent = 0;
    for (int i = 0; i < n; i++)
        if (sched_signal(pids[i], sig) == 0)
            sent++;
    if (self_in_group && sched_signal(self_pid, sig) == 0)
        sent++;
    return sent ? sent : -1;
}

int sched_signal_all(int sig)
{
    uint64_t pids[256];
    int n = 0;
    if (!task_list_head)
        return -1;
    task_t *cur = sched_current_task();
    uint64_t self_tgid = cur ? task_tgid(cur) : (uint64_t)-1;

    spinlock_acquire(&sched_lock);
    task_t *t = task_list_head;
    do
    {
        if (!t->is_thread && t->state != TASK_DEAD && !t->is_kernel_task && !t->is_idle_task &&
            t->parent_pid != TASK_NO_PARENT && t->pid != self_tgid && n < 256)
            pids[n++] = t->pid;
        t = t->next;
    } while (t != task_list_head);
    spinlock_release(&sched_lock);

    int sent = 0;
    for (int i = 0; i < n; i++)
        if (sched_signal(pids[i], sig) == 0)
            sent++;
    return sent ? sent : -1;
}

int sched_signal_slave_holders(const void *pty, int sig)
{
    uint64_t pids[32];
    int n = 0;
    if (!task_list_head)
        return -1;

    spinlock_acquire(&sched_lock);
    task_t *t = task_list_head;
    do
    {
        if (t->state != TASK_DEAD && !t->is_kernel_task && !t->is_idle_task && t->fd_table && n < 32)
        {
            for (int i = 0; i < 3; i++)
            {
                fd_entry_t *e = &t->fd_table->entries[i];
                if (e->used && e->type == FD_PTY_SLAVE && (const void *)e->pty == pty)
                {
                    pids[n++] = t->pid;
                    break;
                }
            }
        }
        t = t->next;
    } while (t != task_list_head);
    spinlock_release(&sched_lock);

    int sent = 0;
    for (int i = 0; i < n; i++)
        if (sched_signal(pids[i], sig) == 0)
            sent++;
    return sent ? sent : -1;
}

int sched_getpgid(uint64_t pid, uint64_t *pgid, uint64_t *sid)
{
    task_t *cur = sched_current_task();
    if (!cur || !task_list_head)
        return -3;
    uint64_t target = pid ? pid : cur->pid;
    int found = 0;
    spinlock_acquire(&sched_lock);
    task_t *t = task_list_head;
    do
    {
        if (t->pid == target && t->state != TASK_DEAD)
        {
            if (pgid)
                *pgid = t->pgid;
            if (sid)
                *sid = t->sid;
            found = 1;
            break;
        }
        t = t->next;
    } while (t != task_list_head);
    spinlock_release(&sched_lock);
    return found ? 0 : -3;
}

int sched_setpgid(uint64_t pid, uint64_t pgid)
{
    task_t *cur = sched_current_task();
    if (!cur || !task_list_head)
        return -3;
    uint64_t target = pid ? pid : cur->pid;
    int ret = -3;

    spinlock_acquire(&sched_lock);
    task_t *t = task_list_head;
    task_t *found = NULL;
    do
    {
        if (t->pid == target && t->state != TASK_DEAD)
        {
            found = t;
            break;
        }
        t = t->next;
    } while (t != task_list_head);

    if (found && (found == cur || found->parent_pid == task_tgid(cur)))
    {
        if (found->sid != cur->sid || found->pid == found->sid)
            ret = -1;
        else
        {
            uint64_t np = pgid ? pgid : found->pid;
            int ok = (np == found->pid);
            if (!ok)
            {
                task_t *u = task_list_head;
                do
                {
                    if (u->pgid == np && u->sid == found->sid && u->state != TASK_DEAD)
                    {
                        ok = 1;
                        break;
                    }
                    u = u->next;
                } while (u != task_list_head);
            }
            if (ok)
            {
                found->pgid = np;
                ret = 0;
            }
            else
                ret = -1;
        }
    }
    spinlock_release(&sched_lock);
    return ret;
}

int64_t sched_setsid(void)
{
    task_t *cur = sched_current_task();
    if (!cur)
        return -1;
    spinlock_acquire(&sched_lock);
    if (cur->pgid == cur->pid)
    {
        spinlock_release(&sched_lock);
        return -1;
    }
    cur->sid = cur->pid;
    cur->pgid = cur->pid;
    spinlock_release(&sched_lock);
    return (int64_t)cur->pid;
}

int sched_policy_of(uint64_t pid, int policy)
{
    int ret = -3;
    uint64_t fl = spinlock_acquire_irqsave(&sched_lock);
    task_t *t = pid ? find_task_by_pid_locked(pid) : sched_current_task();
    if (t && t->state != TASK_DEAD)
    {
        if (policy >= 0)
            t->sched_policy = policy;
        ret = t->sched_policy;
    }
    spinlock_release_irqrestore(&sched_lock, fl);
    return ret;
}

int sched_nice(int which, uint64_t who, int *nice, int set)
{
    int ret = -3, best = 19;
    uint64_t fl = spinlock_acquire_irqsave(&sched_lock);
    task_t *cur = sched_current_task();
    task_t *t = task_list_head;
    if (which == 0 && !who)
        who = cur->pid;
    if (which == 1 && !who)
        who = cur->pgid;
    if (t)
        do
        {
            if (!t->is_kernel_task && t->state != TASK_DEAD &&
                (which == 0 ? t->pid == who : which == 1 ? t->pgid == who : who == 0))
            {
                ret = 0;
                if (set)
                    t->nice = *nice;
                else if (t->nice < best)
                    best = t->nice;
            }
            t = t->next;
        } while (t != task_list_head);
    spinlock_release_irqrestore(&sched_lock, fl);
    if (!set && !ret)
        *nice = best;
    return ret;
}

void sched_itimer(int set, uint64_t value, uint64_t interval, uint64_t *old_value, uint64_t *old_interval)
{
    task_t *t = sched_current_task();
    if (!t)
        return;
    spinlock_acquire(&sched_lock);
    uint64_t now = sched_now_ticks();
    *old_value = t->itimer_next > now ? t->itimer_next - now : 0;
    *old_interval = t->itimer_interval;
    if (set)
    {
        t->itimer_next = value ? now + value : 0;
        t->itimer_interval = value ? interval : 0;
    }
    spinlock_release(&sched_lock);
}
