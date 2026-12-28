/**
 * 
 * @file : /src/libk/core/syscall.c
 * @brief : Syscall dispatcher.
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

#include "syscall.h"
#include "perm.h"
#include "power.h"
#include "elf.h"
#include "../debug/log.h"
#include "../../drv/net/net.h"
#include "../../drv/keyboard.h"
#include "../../drv/keyboard.h"
#include "../../drv/mouse.h"
#include "../../drv/speaker.h"
#include "../../drv/vga.h"
#include "../../drv/disk/fat.h"
#include "../../drv/disk/vfs.h"
#include "../../drv/disk/devfs.h"
#include "fd.h"
#include "../../kernel/signal.h"
#include "../../kernel/sched.h"
#include "../../drv/hpet.h"
#include "../../drv/rtc.h"
#include "../../cpu/uACPI/acpi.h"
#include "../../cpu/gdt.h"
#include "../../cpu/smp.h"
#include "../string.h"
#include "mem.h"
#include "shm.h"
#include "eventfd.h"
#include "epoll.h"
#include "fsx.h"
#include "socket.h"
#include "unix_sock.h"

extern void syscall_entry(void);

#define SHM_VIRT_BASE 0x0000500000000000ULL
#define FB_VIRT_BASE 0x0000600000000000ULL
#define USER_MMAP_START 0x0000200000000000ULL
#define USER_MMAP_END SHM_VIRT_BASE

#define ZEN_PR_SET_NAME 15
#define ZEN_PR_GET_NAME 16
#define ZEN_PR_CAPBSET_READ 23
#define ZEN_PR_CAPBSET_DROP 24
#define ZEN_PR_SET_NO_NEW_PRIVS 38
#define ZEN_PR_GET_NO_NEW_PRIVS 39
#define ZEN_PR_CAP_AMBIENT 47

typedef struct
{
    char name[SHM_NAME_MAX];
    uint64_t phys;
    size_t pages;
    uint32_t refs;
    bool in_use;
    uint32_t owner_uid;
} shm_region_t;

static shm_region_t shm_table[SHM_MAX];

static int shm_name_ok(const char *name)
{
    for (int i = 0; name && i < SHM_MAX; i++)
        if (shm_table[i].in_use && !strcmp(shm_table[i].name, name))
            return perm_ipc(shm_table[i].owner_uid);
    return 1;
}

#define MSR_EFER 0xC0000080
#define MSR_STAR 0xC0000081
#define MSR_LSTAR 0xC0000082
#define MSR_FMASK 0xC0000084
#define MSR_FS_BASE 0xC0000100
#define MSR_KERNEL_GS_BASE 0xC0000101
#define MSR_GS_BASE 0xC0000102

#define UNIX_AF_LOCAL 1
#define UNIX_SOCK_STREAM 1
#define UNIX_SOCK_DGRAM 2
#define UNIX_SOCK_NONBLOCK 04000
#define UNIX_SOCK_CLOEXEC 02000000

#define ZEN_POLLIN 0x0001
#define ZEN_POLLOUT 0x0004
#define ZEN_POLLERR 0x0008
#define ZEN_POLLHUP 0x0010
#define ZEN_POLLNVAL 0x0020

#define ZEN_EPOLLRDHUP 0x2000u
#define ZEN_EPOLLONESHOT 0x40000000u
#define ZEN_EFD_SEMAPHORE 1
#define ZEN_EFD_NONBLOCK 04000
#define ZEN_FD_CLOEXEC_FLAG 02000000

typedef struct
{
    uint16_t family;
    char path[108];
} sa_un_t;

typedef struct
{
    uint64_t addr;
    uint64_t length;
    int32_t prot;
    int32_t flags;
    int32_t fd;
    int32_t pad;
    uint64_t offset;
} zen_mmap_fd_args_t;

typedef struct
{
    void *base;
    uint64_t len;
} zen_iovec_t;

typedef struct
{
    uint64_t iov;
    uint64_t iovlen;
    uint64_t fds;
    uint32_t nfds;
    int32_t flags;
    uint64_t name;
    uint32_t namelen;
    uint32_t pad;
} zen_unix_msg_t;

#define ZEN_MSG_DONTWAIT 0x40
#define ZEN_MSG_CMSG_CLOEXEC 0x40000000
#define ZEN_MSG_CTRUNC 0x8

typedef struct
{
    int fd;
    int16_t events;
    int16_t revents;
} pollfd_t;

static inline void write_msr64(uint32_t msr, uint64_t value)
{
    __asm__ volatile("wrmsr" : : "c"(msr), "a"((uint32_t)value), "d"((uint32_t)(value >> 32)));
}

void syscall_retain_special_user_mappings(page_table_t *pml4)
{
    if (!pml4)
        return;

    for (int i = 0; i < SHM_MAX; i++)
    {
        if (!shm_table[i].in_use)
            continue;
        uint64_t virt = SHM_VIRT_BASE + (uint64_t)i * 0x10000000ULL;
        if (virt_to_phys(pml4, virt) == shm_table[i].phys)
            shm_table[i].refs++;
    }
}

void syscall_release_special_user_mappings(page_table_t *pml4)
{
    if (!pml4)
        return;

    for (int i = 0; i < SHM_MAX; i++)
    {
        if (!shm_table[i].in_use)
            continue;
        uint64_t virt = SHM_VIRT_BASE + (uint64_t)i * 0x10000000ULL;
        if (virt_to_phys(pml4, virt) != shm_table[i].phys)
            continue;
        if (shm_table[i].refs > 0)
            shm_table[i].refs--;
        if (shm_table[i].refs == 0)
        {
            free_pages(shm_table[i].phys, shm_table[i].pages);
            memset(&shm_table[i], 0, sizeof(shm_table[i]));
        }
    }
}

static int unix_sock_copy_user_path(task_t *task, const sa_un_t *addr, char *out, size_t out_len)
{
    if (!task || !addr || !out || out_len == 0)
        return -22;

    if (addr->family != UNIX_AF_LOCAL)
        return -22;

    if (addr->path[0] == '/')
    {
        strncpy(out, addr->path, out_len - 1);
        out[out_len - 1] = '\0';
        return 0;
    }

    if (strcmp(task->cwd, "/") != 0)
        return -22;

    out[0] = '/';
    strncpy(out + 1, addr->path, out_len - 2);
    out[out_len - 1] = '\0';
    return 0;
}

static uint64_t user_page_flags_from_prot(int prot)
{
    uint64_t flags = PAGE_PRESENT | PAGE_USER;
    if (prot & 0x2)
        flags |= PAGE_WRITABLE;
    return flags;
}

static uint64_t user_pte_flags_from_prot(int prot)
{
    uint64_t flags = PAGE_USER;
    if (prot & 0x2)
        flags |= PAGE_WRITABLE;
    if (!(prot & 0x7))
        flags |= PAGE_PROTNONE;
    return flags;
}

static void user_unmap_range(task_t *task, uint64_t start, size_t pages)
{
    if (!task || !task->pml4)
        return;
    vm_unmap_range(task->pml4, start, pages);
}

static uint64_t user_find_mmap_range(task_t *task, uint64_t hint, size_t pages)
{
    if (!task || !task->pml4 || !pages)
        return 0;

    uint64_t size = (uint64_t)pages * PAGE_SIZE;
    uint64_t start = hint ? (hint & ~(uint64_t)(PAGE_SIZE - 1)) : task_vm_owner(task)->mmap_base;
    if (start < USER_MMAP_START)
        start = USER_MMAP_START;

    for (uint64_t base = start; base + size <= USER_MMAP_END;)
    {
        int used = vm_range_last_used(task->pml4, base, pages);
        if (used < 0)
            return base;
        base += (uint64_t)(used + 1) * PAGE_SIZE;
    }

    for (uint64_t base = USER_MMAP_START; base + size <= start;)
    {
        int used = vm_range_last_used(task->pml4, base, pages);
        if (used < 0)
            return base;
        base += (uint64_t)(used + 1) * PAGE_SIZE;
    }

    return 0;
}

static int write_user_u64(task_t *task, uint64_t uaddr, uint64_t value)
{
    if (!task || !task->pml4)
        return -14;

    uint64_t page0 = uaddr & ~(uint64_t)(PAGE_SIZE - 1);
    uint64_t off0 = uaddr & (PAGE_SIZE - 1);
    uint64_t phys0 = vm_user_phys(task->pml4, page0, 1);
    if (!phys0)
        return -14;

    uint8_t bytes[sizeof(uint64_t)];
    memcpy(bytes, &value, sizeof(uint64_t));

    uint8_t *dst0 = (uint8_t *)(phys0 + KERNEL_VIRT_OFFSET + off0);
    size_t first = PAGE_SIZE - off0;
    if (first >= sizeof(uint64_t))
    {
        memcpy(dst0, bytes, sizeof(uint64_t));
        return 0;
    }

    memcpy(dst0, bytes, first);

    uint64_t page1 = page0 + PAGE_SIZE;
    uint64_t phys1 = vm_user_phys(task->pml4, page1, 1);
    if (!phys1)
        return -14;

    uint8_t *dst1 = (uint8_t *)(phys1 + KERNEL_VIRT_OFFSET);
    memcpy(dst1, bytes + first, sizeof(uint64_t) - first);
    return 0;
}

static int map_user_page_checked(page_table_t *pml4, uint64_t virt, uint64_t phys, uint64_t flags)
{
    if (!pml4 || !phys)
        return -1;

    map_page(pml4, virt, phys, flags);
    if (virt_to_phys(pml4, virt) != phys)
        return -1;

    return 0;
}

typedef struct __attribute__((packed))
{
    uint32_t events;
    uint64_t data;
} zen_epoll_event_t;

static int epoll_collect(task_t *task, epoll_obj_t *ep, zen_epoll_event_t *out, int max, int dry);

static int poll_entry_once(task_t *task, pollfd_t *pfd)
{
    if (!pfd)
        return 0;

    pfd->revents = 0;
    if (pfd->fd < 0)
        return 0;

    if (pfd->fd < 3 && (!task || !task->fd_table || !task->fd_table->entries[pfd->fd].used))
    {
        pfd->revents = pfd->events & (ZEN_POLLIN | ZEN_POLLOUT);
        return pfd->revents != 0;
    }

    if (!task || !task->fd_table || pfd->fd >= TASK_MAX_FDS ||
        !task->fd_table->entries[pfd->fd].used)
    {
        pfd->revents = ZEN_POLLNVAL;
        return 1;
    }

    fd_entry_t *e = &task->fd_table->entries[pfd->fd];
    switch (e->type)
    {
    case FD_INOTIFY:
        pfd->revents = inotify_readable(e->inotify) ? (pfd->events & ZEN_POLLIN) : 0;
        break;
    case FD_FILE:
    case FD_SHM:
        pfd->revents = pfd->events & (ZEN_POLLIN | ZEN_POLLOUT);
        break;
    case FD_DIR:
        pfd->revents = pfd->events & ZEN_POLLIN;
        break;
    case FD_DEV:
    {
        int readable = 1;
        if (e->dev_ops && e->dev_ops->poll)
            readable = e->dev_ops->poll();
        pfd->revents = pfd->events & ZEN_POLLOUT;
        if (readable)
            pfd->revents |= pfd->events & ZEN_POLLIN;
        break;
    }
    case FD_STDIO:
        pfd->revents = pfd->events & (ZEN_POLLIN | ZEN_POLLOUT);
        break;
    case FD_PIPE_READ:
    {
        uint64_t flags = spinlock_acquire_irqsave(&e->pipe->lock);
        if ((pfd->events & ZEN_POLLIN) && (e->pipe->count > 0 || e->pipe->write_closed))
            pfd->revents |= ZEN_POLLIN;
        if (e->pipe->write_closed)
            pfd->revents |= ZEN_POLLHUP;
        spinlock_release_irqrestore(&e->pipe->lock, flags);
        break;
    }
    case FD_PIPE_WRITE:
    {
        uint64_t flags = spinlock_acquire_irqsave(&e->pipe->lock);
        if (e->pipe->read_closed)
            pfd->revents |= ZEN_POLLERR;
        else if ((pfd->events & ZEN_POLLOUT) && e->pipe->count < 4096)
            pfd->revents |= ZEN_POLLOUT;
        spinlock_release_irqrestore(&e->pipe->lock, flags);
        break;
    }
    case FD_PTY_MASTER:
    {
        uint64_t flags = spinlock_acquire_irqsave(&e->pty->lock);
        if ((pfd->events & ZEN_POLLIN) && e->pty->s2m_count > 0)
            pfd->revents |= ZEN_POLLIN;
        if ((pfd->events & ZEN_POLLOUT) && e->pty->slave_open)
            pfd->revents |= ZEN_POLLOUT;
        if (!e->pty->slave_open)
            pfd->revents |= ZEN_POLLHUP;
        spinlock_release_irqrestore(&e->pty->lock, flags);
        break;
    }
    case FD_PTY_SLAVE:
    {
        uint64_t flags = spinlock_acquire_irqsave(&e->pty->lock);
        if ((pfd->events & ZEN_POLLIN) && (e->pty->m2s_count > 0 || e->pty->eof_pending))
            pfd->revents |= ZEN_POLLIN;
        if ((pfd->events & ZEN_POLLOUT) && e->pty->master_open)
            pfd->revents |= ZEN_POLLOUT;
        if (!e->pty->master_open)
            pfd->revents |= ZEN_POLLHUP;
        spinlock_release_irqrestore(&e->pty->lock, flags);
        break;
    }
    case FD_UNIX_SOCK:
    {
        uint64_t flags = spinlock_acquire_irqsave(&e->usock->lock);
        if ((pfd->events & ZEN_POLLIN) && (e->usock->rcount > 0 || e->usock->rec_count > 0 || e->usock->read_closed))
            pfd->revents |= ZEN_POLLIN;
        if ((pfd->events & ZEN_POLLOUT) && e->usock->peer && !e->usock->peer->read_closed)
            pfd->revents |= ZEN_POLLOUT;
        if (e->usock->write_closed || e->usock->state == US_CLOSED)
            pfd->revents |= ZEN_POLLHUP;
        spinlock_release_irqrestore(&e->usock->lock, flags);
        break;
    }
    case FD_INET_SOCK:
    {
        uint32_t r = zsock_poll(e->isock);
        if ((pfd->events & ZEN_POLLIN) && (r & ZS_IN))
            pfd->revents |= ZEN_POLLIN;
        if ((pfd->events & ZEN_POLLOUT) && (r & ZS_OUT))
            pfd->revents |= ZEN_POLLOUT;
        if (r & ZS_ERR)
            pfd->revents |= ZEN_POLLERR;
        if (r & ZS_HUP)
            pfd->revents |= ZEN_POLLHUP;
        break;
    }
    case FD_EVENTFD:
        if ((pfd->events & ZEN_POLLIN) && eventfd_obj_readable(e->eventfd))
            pfd->revents |= ZEN_POLLIN;
        if ((pfd->events & ZEN_POLLOUT) && eventfd_obj_writable(e->eventfd))
            pfd->revents |= ZEN_POLLOUT;
        break;
    case FD_EPOLL:
        if ((pfd->events & ZEN_POLLIN) && epoll_collect(task, e->epoll, NULL, 1, 1) > 0)
            pfd->revents |= ZEN_POLLIN;
        break;
    default:
        pfd->revents = ZEN_POLLNVAL;
        break;
    }

    return pfd->revents != 0;
}

static int epoll_collect(task_t *task, epoll_obj_t *ep, zen_epoll_event_t *out, int max, int dry)
{
    int n = 0;
    uint64_t f = spinlock_acquire_irqsave(&ep->lock);
    uint32_t i = 0;
    while (i < ep->count && n < max)
    {
        epoll_item_t *it = &ep->items[i];
        int valid = 1;
        if (it->fd >= TASK_MAX_FDS)
            valid = 0;
        else if (task->fd_table && (it->fd >= 3 || task->fd_table->entries[it->fd].used))
        {
            fd_entry_t *fe = &task->fd_table->entries[it->fd];
            valid = fe->used && (int)fe->type == it->type &&
                    (it->type == FD_STDIO || (void *)fe->file == it->obj);
        }
        else if (it->fd >= 3)
            valid = 0;
        if (!valid)
        {
            ep->items[i] = ep->items[--ep->count];
            continue;
        }
        if (!it->armed)
        {
            i++;
            continue;
        }

        pollfd_t p;
        p.fd = it->fd;
        p.events = (int16_t)(it->events & (ZEN_POLLIN | ZEN_POLLOUT));
        p.revents = 0;
        poll_entry_once(task, &p);

        uint32_t rev = (uint32_t)(uint16_t)p.revents & (it->events | ZEN_POLLERR | ZEN_POLLHUP);
        if ((it->events & ZEN_EPOLLRDHUP) && (p.revents & ZEN_POLLHUP))
            rev |= ZEN_EPOLLRDHUP;
        if (p.revents & ZEN_POLLNVAL)
            rev = 0;
        if (rev)
        {
            if (out && !dry)
            {
                out[n].events = rev;
                out[n].data = it->data;
            }
            n++;
            if (!dry && (it->events & ZEN_EPOLLONESHOT))
                it->armed = 0;
        }
        i++;
    }
    spinlock_release_irqrestore(&ep->lock, f);
    return n;
}

static int epoll_type_ok(int type)
{
    return type == FD_STDIO || type == FD_PIPE_READ || type == FD_PIPE_WRITE || type == FD_PTY_MASTER ||
           type == FD_PTY_SLAVE || type == FD_UNIX_SOCK || type == FD_INET_SOCK || type == FD_EVENTFD ||
           type == FD_DEV || type == FD_INOTIFY;
}

static zsock_t *inet_sock_from_fd(int fd)
{
    task_t *cur = sched_current_task();
    if (!cur || !cur->fd_table || fd < 0 || fd >= TASK_MAX_FDS)
        return NULL;
    fd_entry_t *e = &cur->fd_table->entries[fd];
    if (!e->used || e->type != FD_INET_SOCK)
        return NULL;
    return e->isock;
}

static int poll_fds_once(pollfd_t *fds, size_t count)
{
    task_t *task = sched_current_task();
    int ready = 0;
    for (size_t i = 0; i < count; i++)
        ready += poll_entry_once(task, &fds[i]);
    return ready;
}

void init_syscalls(void)
{
    uint64_t star = ((uint64_t)0x08 << 32) | ((uint64_t)0x13 << 48);
    write_msr64(MSR_STAR, star);

    uint64_t lstar = (uint64_t)&syscall_entry;
    write_msr64(MSR_LSTAR, lstar);

    uint64_t fmask = 0x200;
    write_msr64(MSR_FMASK, fmask);

    uint32_t efer_lo, efer_hi;
    __asm__ volatile("rdmsr" : "=a"(efer_lo), "=d"(efer_hi) : "c"(MSR_EFER));
    efer_lo |= 1;
    write_msr64(MSR_EFER, ((uint64_t)efer_hi << 32) | efer_lo);

    write_msr64(MSR_FS_BASE, 0);
    write_msr64(MSR_KERNEL_GS_BASE, 0);

    tss_t *cpu_tss = gdt_get_tss(smp_current_cpu_index());
    if (!cpu_tss)
        cpu_tss = gdt_get_tss(smp_bsp_cpu_index());

    uint64_t kernel_gs_base = (uint64_t)cpu_tss;
    write_msr64(MSR_GS_BASE, kernel_gs_base);

    log("Syscalls initialized.", 4, 0);
}

void syscall_prepare_user_return(uint64_t gs_base)
{
    task_t *current = sched_current_task();
    tss_t *cpu_tss = gdt_get_tss(smp_current_cpu_index());
    if (!cpu_tss)
        cpu_tss = gdt_get_tss(smp_bsp_cpu_index());

    write_msr64(MSR_FS_BASE, current ? current->user_fs_base : 0);
    write_msr64(MSR_KERNEL_GS_BASE, gs_base);

    uint64_t kernel_gs_base = (uint64_t)cpu_tss;
    write_msr64(MSR_GS_BASE, kernel_gs_base);
}

void syscall_prepare_sysret_return(uint64_t gs_base)
{
    task_t *current = sched_current_task();
    tss_t *cpu_tss = gdt_get_tss(smp_current_cpu_index());
    if (!cpu_tss)
        cpu_tss = gdt_get_tss(smp_bsp_cpu_index());

    write_msr64(MSR_FS_BASE, current ? current->user_fs_base : 0);
    uint64_t kernel_gs_base = (uint64_t)cpu_tss;
    write_msr64(MSR_KERNEL_GS_BASE, kernel_gs_base);
    write_msr64(MSR_GS_BASE, gs_base);
}

#define SIGCTX_SIZE 320
#define SIGFRAME_SIZE (64 + SIGCTX_SIZE)

typedef struct {
    uint64_t uc_flags;
    uint64_t uc_link;
    uint64_t ss_sp;
    uint64_t ss_size;
    uint64_t ss_flags;
    uint64_t gregs[23];
    uint64_t sigmask;
} zen_ucontext_t;

typedef struct {
    int32_t signo;
    int32_t code;
    uint64_t rest[5];
} zen_siginfo_t;

static uint64_t write_signal_context(task_t *task, uint64_t addr, int sig, const registers_t *r)
{
    zen_ucontext_t *uc = (zen_ucontext_t *)addr;
    zen_siginfo_t *info = (zen_siginfo_t *)(addr + sizeof(*uc));
    memset(uc, 0, sizeof(*uc));
    memset(info, 0, sizeof(*info));
    uint64_t gregs[23] = {r->r8, r->r9, r->r10, r->r11, r->r12, r->r13, r->r14, r->r15,
                          r->rdi, r->rsi, r->rbp, r->rbx, r->rdx, r->rax, r->rcx, r->userrsp,
                          r->rip, r->rflags, 0, r->err_code, r->int_no, 0, 0};
    memcpy(uc->gregs, gregs, sizeof(gregs));
    uc->ss_sp = task->sas_sp;
    uc->ss_size = task->sas_size;
    uc->sigmask = task->sig_mask >> 1;
    info->signo = sig;
    return addr + sizeof(*uc);
}

static int signal_interrupts(task_t *task)
{
    uint64_t avail = __atomic_load_n(&task->sig_pending, __ATOMIC_ACQUIRE) & ~task->sig_mask;
    for (int sig = 1; avail && sig < NSIG; sig++)
    {
        if (!(avail & (1ull << sig)))
            continue;
        uint64_t handler = task->sighandlers[sig].handler;
        if (handler == SIG_IGN)
            continue;
        if (handler == SIG_DFL &&
            (sig == SIGCHLD || sig == SIGCONT || sig == SIGURG || sig == SIGWINCH))
            continue;
        return 1;
    }
    return 0;
}

static int user_range_mapped(task_t *task, uint64_t addr, uint64_t len)
{
    if (!task || !task->pml4 || len == 0)
        return 0;
    if (addr < USER_SPACE_START || addr + len < addr || addr + len > USER_SPACE_END)
        return 0;
    uint64_t first = addr & ~(uint64_t)(PAGE_SIZE - 1);
    uint64_t last = (addr + len - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    return vm_range_accessible(task->pml4, first, (size_t)((last - first) / PAGE_SIZE) + 1);
}

#define ZEN_SA_ONSTACK (1ull << 3)
#define ZEN_SS_ONSTACK 1
#define ZEN_SS_DISABLE 2
#define ZEN_MINSIGSTKSZ 2048

typedef struct {
    uint64_t sp;
    uint64_t size;
    int flags;
} zen_stack_t;

static int on_alt_stack(task_t *task, uint64_t rsp)
{
    return task->sas_size && rsp > task->sas_sp && rsp <= task->sas_sp + task->sas_size;
}

static uint64_t signal_stack_top(task_t *task, zen_sigaction_t *sa, uint64_t rsp, uint64_t need)
{
    if ((sa->flags & ZEN_SA_ONSTACK) && task->sas_size && !on_alt_stack(task, rsp))
        return task->sas_size >= need + 128 ? task->sas_sp + task->sas_size : 0;
    return rsp - 128;
}

static void signal_deliver_on_return(task_t *task, uint64_t *frame, uint64_t *retval)
{
    if (!task || !frame || !task->sig_pending)
        return;

    for (int sig = 1; sig < NSIG; sig++)
    {
        if (!(task->sig_pending & (1ull << sig)))
            continue;
        if (task->sig_mask & (1ull << sig))
            continue;

        task->sig_pending &= ~(1ull << sig);
        zen_sigaction_t *sa = &task->sighandlers[sig];

        if (sa->handler == SIG_DFL || sa->handler == 0)
        {
            if (sig == SIGCHLD || sig == SIGCONT || sig == SIGURG || sig == SIGWINCH)
                continue;
            if (sig == SIGTSTP || sig == SIGTTIN || sig == SIGTTOU)
            {
                sched_stop_current();
                continue;
            }
            task->exit_code = sig;
            task->term_sig = sig;
            task->state = TASK_DEAD;
            sched_yield();
            return;
        }

        if (sa->handler == SIG_IGN)
            continue;

        uint64_t user_rsp = frame[8];
        uint64_t top = signal_stack_top(task, sa, user_rsp, SIGFRAME_SIZE);
        uint64_t S = ((top - SIGFRAME_SIZE) & ~(uint64_t)0xF) - 8;
        if (!top || user_rsp >= USER_SPACE_END || !user_range_mapped(task, S, SIGFRAME_SIZE))
        {
            task->exit_code = SIGSEGV;
            task->term_sig = SIGSEGV;
            task->state = TASK_DEAD;
            sched_yield();
            return;
        }

        uint64_t *sf = (uint64_t *)S;
        uint8_t *tramp = (uint8_t *)(S + 48);
        sf[0] = S + 48;
        sf[1] = *retval;
        sf[2] = frame[7];
        sf[3] = frame[6];
        sf[4] = task->sig_restore_mask ? task->sig_saved_mask : task->sig_mask;
        task->sig_restore_mask = 0;
        sf[5] = user_rsp;
        sf[7] = 0;
        registers_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.r15 = frame[0];
        ctx.r14 = frame[1];
        ctx.r13 = frame[2];
        ctx.r12 = frame[3];
        ctx.rbp = frame[4];
        ctx.rbx = frame[5];
        ctx.rflags = frame[6];
        ctx.rip = frame[7];
        ctx.userrsp = user_rsp;
        ctx.rax = *retval;
        frame[10] = write_signal_context(task, S + 64, sig, &ctx);
        frame[11] = S + 64;
        tramp[0] = 0xB8;
        tramp[1] = (uint8_t)(SYSCALL_SIGRETURN & 0xFF);
        tramp[2] = (uint8_t)((SYSCALL_SIGRETURN >> 8) & 0xFF);
        tramp[3] = 0;
        tramp[4] = 0;
        tramp[5] = 0x0F;
        tramp[6] = 0x05;

        task->sig_mask |= (sa->mask << 1) | (1ull << sig);
        frame[7] = sa->handler;
        frame[8] = S;
        frame[9] = (uint64_t)sig;
        return;
    }

    if (task->sig_restore_mask)
    {
        task->sig_mask = task->sig_saved_mask;
        task->sig_restore_mask = 0;
    }
}

#define ASYNC_SIG_MAGIC 0x5A4E53494741594EULL
#define ASYNC_REGS_OFF 64
#define ASYNC_FPU_OFF (ASYNC_REGS_OFF + ((sizeof(registers_t) + 63) & ~(size_t)63))
#define ASYNC_CTX_OFF (ASYNC_FPU_OFF + 64 + FPU_STATE_AREA)
#define ASYNC_SIGFRAME_SIZE (ASYNC_CTX_OFF + SIGCTX_SIZE)
#define USER_CS_SEL 0x23
#define USER_SS_SEL 0x1B

extern void sig_return_iret(registers_t *regs) __attribute__((noreturn));

static void signal_kill_current(task_t *task, int code)
{
    task->exit_code = code;
    task->term_sig = code;
    task->state = TASK_DEAD;
    sched_yield();
}

void signal_deliver_on_interrupt(registers_t *regs)
{
    if ((regs->cs & 3) != 3)
        return;
    task_t *task = sched_current_task();
    if (!task || task->is_kernel_task || task->is_idle_task)
        return;

    for (;;)
    {
        uint64_t avail = __atomic_load_n(&task->sig_pending, __ATOMIC_ACQUIRE) & ~task->sig_mask;
        if (!avail)
            return;

        int sig = 1;
        while (sig < NSIG && !(avail & (1ull << sig)))
            sig++;
        if (sig >= NSIG)
            return;

        __atomic_fetch_and(&task->sig_pending, ~(1ull << sig), __ATOMIC_ACQ_REL);
        zen_sigaction_t *sa = &task->sighandlers[sig];

        if (sa->handler == SIG_DFL || sa->handler == 0)
        {
            if (sig == SIGCHLD || sig == SIGCONT || sig == SIGURG || sig == SIGWINCH)
                continue;
            if (sig == SIGTSTP || sig == SIGTTIN || sig == SIGTTOU)
            {
                sched_stop_current();
                continue;
            }
            signal_kill_current(task, sig);
            return;
        }

        if (sa->handler == SIG_IGN)
            continue;

        uint64_t user_rsp = regs->userrsp;
        uint64_t top = signal_stack_top(task, sa, user_rsp, ASYNC_SIGFRAME_SIZE);
        if (user_rsp >= USER_SPACE_END || top < USER_SPACE_START + ASYNC_SIGFRAME_SIZE)
        {
            signal_kill_current(task, SIGSEGV);
            return;
        }
        uint64_t S = ((top - ASYNC_SIGFRAME_SIZE) & ~(uint64_t)0x3F) - 8;
        if (!user_range_mapped(task, S, ASYNC_SIGFRAME_SIZE))
        {
            signal_kill_current(task, SIGSEGV);
            return;
        }

        uint64_t *sf = (uint64_t *)S;
        uint8_t *tramp = (uint8_t *)(S + 48);
        sf[0] = S + 48;
        sf[1] = regs->rax;
        sf[2] = regs->rip;
        sf[3] = regs->rflags;
        sf[4] = task->sig_mask;
        sf[5] = user_rsp;
        sf[7] = ASYNC_SIG_MAGIC;
        tramp[0] = 0xB8;
        tramp[1] = (uint8_t)(SYSCALL_SIGRETURN & 0xFF);
        tramp[2] = (uint8_t)((SYSCALL_SIGRETURN >> 8) & 0xFF);
        tramp[3] = 0;
        tramp[4] = 0;
        tramp[5] = 0x0F;
        tramp[6] = 0x05;
        memcpy((void *)(S + ASYNC_REGS_OFF), regs, sizeof(registers_t));
        fpu_save_state((void *)(S + ASYNC_FPU_OFF));
        regs->rsi = write_signal_context(task, S + ASYNC_CTX_OFF, sig, regs);
        regs->rdx = S + ASYNC_CTX_OFF;

        task->sig_mask |= (sa->mask << 1) | (1ull << sig);
        regs->rip = sa->handler;
        regs->userrsp = S;
        regs->rdi = (uint64_t)sig;
        regs->rflags &= ~0x400ULL;
        return;
    }
}

static int64_t console_read_fallback(void *buffer, uint32_t size)
{
    if (!buffer)
        return -1;
    if (!size)
        return 0;

    char *cbuf = (char *)buffer;
    uint32_t total = 0;
    while (total < size)
    {
        char c = 0;
        while (!c)
        {
            uint32_t seq = sched_io_seq();
            c = get_key();
            if (!c)
                sched_wait_io(seq, 20);
        }
        cbuf[total++] = c;
        if (c == '\n' || kbd_pending_chars() == 0)
            break;
    }
    return (int64_t)total;
}

static zen_termios_t console_tio;
static int console_tio_ready;
static int32_t console_pgrp;
static int32_t console_sid;
static volatile uint32_t console_sig_pending;

static void console_tio_init(void)
{
    if (console_tio_ready)
        return;
    memset(&console_tio, 0, sizeof(console_tio));
    console_tio.c_iflag = ZEN_ICRNL | ZEN_IXON;
    console_tio.c_oflag = ZEN_OPOST | ZEN_ONLCR;
    console_tio.c_cflag = ZEN_CS8 | ZEN_CREAD;
    console_tio.c_lflag = ZEN_ISIG | ZEN_ICANON | ZEN_ECHO | ZEN_ECHOE | ZEN_ECHOK | ZEN_IEXTEN;
    console_tio.c_cc[ZEN_VINTR] = 3;
    console_tio.c_cc[ZEN_VQUIT] = 28;
    console_tio.c_cc[ZEN_VERASE] = 127;
    console_tio.c_cc[ZEN_VKILL] = 21;
    console_tio.c_cc[ZEN_VEOF] = 4;
    console_tio.c_cc[ZEN_VTIME] = 0;
    console_tio.c_cc[ZEN_VMIN] = 1;
    console_tio.c_cc[ZEN_VSTART] = 17;
    console_tio.c_cc[ZEN_VSTOP] = 19;
    console_tio.c_cc[ZEN_VSUSP] = 26;
    console_tio_ready = 1;
}

int tty_console_intercept(char c)
{
    console_tio_init();
    if (console_pgrp <= 0 || !(console_tio.c_lflag & ZEN_ISIG))
        return 0;
    uint8_t uc = (uint8_t)c;
    int sig = 0;
    if (console_tio.c_cc[ZEN_VINTR] && uc == console_tio.c_cc[ZEN_VINTR])
        sig = SIGINT;
    else if (console_tio.c_cc[ZEN_VQUIT] && uc == console_tio.c_cc[ZEN_VQUIT])
        sig = SIGQUIT;
    else if (console_tio.c_cc[ZEN_VSUSP] && uc == console_tio.c_cc[ZEN_VSUSP])
        sig = SIGTSTP;
    if (!sig)
        return 0;
    __atomic_or_fetch(&console_sig_pending, 1u << sig, __ATOMIC_SEQ_CST);
    sched_wake_io();
    return 1;
}

void tty_daemon(void)
{
    for (;;)
    {
        uint32_t seq = sched_io_seq();
        uint32_t pend = __atomic_exchange_n(&console_sig_pending, 0, __ATOMIC_SEQ_CST);
        if (pend && console_pgrp > 0)
        {
            for (int sig = 1; sig < 32; sig++)
                if (pend & (1u << sig))
                    sched_signal_pgrp((uint64_t)console_pgrp, sig);
        }
        sched_wait_io(seq, 50);
    }
}

static void pty_signal_foreground(pty_buf_t *pty, int32_t pg, int sig)
{
    if (pg > 0 && sched_signal_pgrp((uint64_t)pg, sig) > 0)
        return;
    sched_signal_slave_holders(pty, sig);
}

int tty_console_ioctl(unsigned long req, void *argp)
{
    console_tio_init();
    task_t *c = sched_current_task();
    int32_t cpg = c ? (int32_t)c->pgid : 0;
    int32_t csid = c ? (int32_t)c->sid : 0;

    switch (req)
    {
    case ZEN_TCGETS:
        if (!argp)
            return -14;
        memcpy(argp, &console_tio, sizeof(console_tio));
        return 0;
    case ZEN_TCSETS:
    case ZEN_TCSETSW:
    case ZEN_TCSETSF:
        if (!argp)
            return -14;
        memcpy(&console_tio, argp, sizeof(console_tio));
        if (req == ZEN_TCSETSF)
            while (get_key())
                ;
        return 0;
    case ZEN_TIOCGWINSZ:
    {
        if (!argp)
            return -14;
        zen_winsize_t *ws = (zen_winsize_t *)argp;
        ws->ws_col = framebuffer_width ? (uint16_t)(framebuffer_width / 8) : 80;
        ws->ws_row = framebuffer_height ? (uint16_t)(framebuffer_height / 16) : 25;
        ws->ws_xpixel = (uint16_t)framebuffer_width;
        ws->ws_ypixel = (uint16_t)framebuffer_height;
        return 0;
    }
    case ZEN_FIONREAD:
        if (!argp)
            return -14;
        *(int *)argp = (int)kbd_pending_chars();
        return 0;
    case ZEN_TIOCGPGRP:
        if (!argp)
            return -14;
        *(int *)argp = console_pgrp > 0 ? console_pgrp : cpg;
        return 0;
    case ZEN_TIOCSPGRP:
        if (!argp)
            return -14;
        if (*(int *)argp <= 0)
            return -22;
        console_pgrp = *(int *)argp;
        return 0;
    case ZEN_TIOCSCTTY:
        console_sid = csid;
        if (console_pgrp <= 0)
            console_pgrp = cpg;
        return 0;
    case ZEN_TIOCGSID:
        if (!argp)
            return -14;
        *(int *)argp = console_sid ? console_sid : csid;
        return 0;
    case ZEN_TCFLSH:
    {
        int q = (int)(uintptr_t)argp;
        if (q == 0 || q == 2)
            while (get_key())
                ;
        return 0;
    }
    case ZEN_TIOCOUTQ:
    case ZEN_TIOCGETD:
        if (argp)
            *(int *)argp = 0;
        return 0;
    case ZEN_TIOCSWINSZ:
    case ZEN_TCSBRK:
    case ZEN_TCXONC:
    case ZEN_TIOCEXCL:
    case ZEN_TIOCNXCL:
    case ZEN_TIOCNOTTY:
    case ZEN_FIONBIO:
        return 0;
    default:
        return -25;
    }
}

static int64_t console_ioctl_fallback(unsigned long req, void *argp)
{
    return tty_console_ioctl(req, argp);
}

static int pty_push_m2s(pty_buf_t *pty, uint8_t ch)
{
    if (pty->m2s_count >= PTY_BUF_SIZE)
        return 0;
    pty->m2s_data[pty->m2s_write] = ch;
    pty->m2s_write = (pty->m2s_write + 1) % PTY_BUF_SIZE;
    pty->m2s_count++;
    return 1;
}

static uint32_t pipe_read_locked(pipe_buf_t *pipe, uint8_t *dst, uint32_t size)
{
    uint32_t first = 4096 - pipe->read_pos;
    if (first > size)
        first = size;
    memcpy(dst, pipe->data + pipe->read_pos, first);
    pipe->read_pos = (pipe->read_pos + first) % 4096;
    if (first == size)
        return first;
    uint32_t second = size - first;
    memcpy(dst + first, pipe->data + pipe->read_pos, second);
    pipe->read_pos = (pipe->read_pos + second) % 4096;
    return size;
}

static uint32_t pipe_write_locked(pipe_buf_t *pipe, const uint8_t *src, uint32_t size)
{
    uint32_t first = 4096 - pipe->write_pos;
    if (first > size)
        first = size;
    memcpy(pipe->data + pipe->write_pos, src, first);
    pipe->write_pos = (pipe->write_pos + first) % 4096;
    if (first == size)
        return first;
    uint32_t second = size - first;
    memcpy(pipe->data + pipe->write_pos, src + first, second);
    pipe->write_pos = (pipe->write_pos + second) % 4096;
    return size;
}

static int pty_pop_m2s(pty_buf_t *pty, uint8_t *out)
{
    if (pty->m2s_count == 0)
        return 0;
    if (out)
        *out = pty->m2s_data[pty->m2s_read];
    pty->m2s_read = (pty->m2s_read + 1) % PTY_BUF_SIZE;
    pty->m2s_count--;
    if (pty->m2s_ready > 0)
        pty->m2s_ready--;
    return 1;
}

static int pty_pop_m2s_tail_unready(pty_buf_t *pty)
{
    if (pty->m2s_count <= pty->m2s_ready || pty->m2s_count == 0)
        return 0;
    pty->m2s_write = (pty->m2s_write + PTY_BUF_SIZE - 1) % PTY_BUF_SIZE;
    pty->m2s_count--;
    return 1;
}

static int pty_push_s2m_nowait(pty_buf_t *pty, uint8_t ch)
{
    if (pty->s2m_count >= PTY_BUF_SIZE)
        return 0;
    pty->s2m_data[pty->s2m_write] = ch;
    pty->s2m_write = (pty->s2m_write + 1) % PTY_BUF_SIZE;
    pty->s2m_count++;
    return 1;
}

static int pty_push_s2m_wait(pty_buf_t *pty, uint8_t ch)
{
    while (1)
    {
        uint32_t seq = sched_io_seq();
        uint64_t rflags = spinlock_acquire_irqsave(&pty->lock);
        if (pty->s2m_count < PTY_BUF_SIZE)
        {
            int ok = pty_push_s2m_nowait(pty, ch);
            spinlock_release_irqrestore(&pty->lock, rflags);
            return ok;
        }
        if (!pty->master_open)
        {
            spinlock_release_irqrestore(&pty->lock, rflags);
            return 0;
        }
        spinlock_release_irqrestore(&pty->lock, rflags);
        sched_wait_io(seq, 20);
    }
}

static void pty_write_echo(pty_buf_t *pty, uint8_t ch)
{
    pty_push_s2m_nowait(pty, ch);
}

static void pty_defaults(pty_buf_t *pty)
{
    spinlock_init(&pty->lock);
    pty->iflag = ZEN_ICRNL | ZEN_IXON;
    pty->oflag = ZEN_OPOST | ZEN_ONLCR;
    pty->cflag = ZEN_CREAD | ZEN_CS8;
    pty->lflag = ZEN_ISIG | ZEN_ICANON | ZEN_ECHO | ZEN_ECHOE | ZEN_ECHOK | ZEN_IEXTEN;
    memset(pty->cc, 0, sizeof(pty->cc));
    pty->cc[ZEN_VINTR] = 3;
    pty->cc[ZEN_VQUIT] = 28;
    pty->cc[ZEN_VERASE] = 127;
    pty->cc[ZEN_VKILL] = 21;
    pty->cc[ZEN_VEOF] = 4;
    pty->cc[ZEN_VTIME] = 0;
    pty->cc[ZEN_VMIN] = 1;
    pty->cc[ZEN_VSTART] = 17;
    pty->cc[ZEN_VSTOP] = 19;
    pty->cc[ZEN_VSUSP] = 26;
    pty->ispeed = 38400;
    pty->ospeed = 38400;
}

static void pty_export_termios(pty_buf_t *pty, zen_termios_t *t)
{
    if (!pty || !t)
        return;
    uint64_t rflags = spinlock_acquire_irqsave(&pty->lock);
    memset(t, 0, sizeof(*t));
    t->c_iflag = pty->iflag;
    t->c_oflag = pty->oflag;
    t->c_cflag = pty->cflag;
    t->c_lflag = pty->lflag;
    memcpy(t->c_cc, pty->cc, sizeof(pty->cc));
    t->c_ispeed = pty->ispeed;
    t->c_ospeed = pty->ospeed;
    spinlock_release_irqrestore(&pty->lock, rflags);
}

static void pty_import_termios(pty_buf_t *pty, const zen_termios_t *t, int flush_input)
{
    if (!pty || !t)
        return;
    uint64_t rflags = spinlock_acquire_irqsave(&pty->lock);
    uint32_t old_lflag = pty->lflag;
    pty->iflag = t->c_iflag;
    pty->oflag = t->c_oflag;
    pty->cflag = t->c_cflag;
    pty->lflag = t->c_lflag;
    memcpy(pty->cc, t->c_cc, sizeof(pty->cc));
    pty->ispeed = t->c_ispeed;
    pty->ospeed = t->c_ospeed;
    if (flush_input)
    {
        pty->m2s_read = 0;
        pty->m2s_write = 0;
        pty->m2s_count = 0;
        pty->m2s_ready = 0;
        pty->eof_pending = 0;
        pty->esc_state = 0;
    }
    if ((old_lflag & ZEN_ICANON) == 0 || (pty->lflag & ZEN_ICANON) == 0)
    {
        pty->m2s_ready = pty->m2s_count;
        if ((pty->lflag & ZEN_ICANON) == 0)
        {
            pty->eof_pending = 0;
            pty->esc_state = 0;
        }
    }
    spinlock_release_irqrestore(&pty->lock, rflags);
}

static int64_t pty_slave_read_impl(pty_buf_t *pty, uint8_t *dst, uint32_t size)
{
    uint32_t n = 0;
    if (size == 0)
        return 0;

    uint64_t rflags = spinlock_acquire_irqsave(&pty->lock);
    int canonical = (pty->lflag & ZEN_ICANON) != 0;
    uint8_t vmin = pty->cc[ZEN_VMIN];
    spinlock_release_irqrestore(&pty->lock, rflags);

    if (canonical)
    {
        while (n < size)
        {
            while (1)
            {
                uint32_t seq = sched_io_seq();
                rflags = spinlock_acquire_irqsave(&pty->lock);
                if (pty->m2s_ready > 0)
                {
                    spinlock_release_irqrestore(&pty->lock, rflags);
                    break;
                }
                if (pty->eof_pending)
                {
                    pty->eof_pending = 0;
                    spinlock_release_irqrestore(&pty->lock, rflags);
                    return (int64_t)n;
                }
                if (!pty->master_open)
                {
                    spinlock_release_irqrestore(&pty->lock, rflags);
                    return (int64_t)n;
                }
                spinlock_release_irqrestore(&pty->lock, rflags);
                sched_wait_io(seq, 20);
            }
            uint8_t ch = 0;
            rflags = spinlock_acquire_irqsave(&pty->lock);
            if (!pty_pop_m2s(pty, &ch))
            {
                spinlock_release_irqrestore(&pty->lock, rflags);
                continue;
            }
            spinlock_release_irqrestore(&pty->lock, rflags);
            dst[n++] = ch;
            if (ch == '\n')
                break;
        }
        return (int64_t)n;
    }

    if (vmin == 0)
    {
        while (n < size)
        {
            uint8_t ch = 0;
            rflags = spinlock_acquire_irqsave(&pty->lock);
            if (!pty_pop_m2s(pty, &ch))
            {
                spinlock_release_irqrestore(&pty->lock, rflags);
                break;
            }
            spinlock_release_irqrestore(&pty->lock, rflags);
            dst[n++] = ch;
        }
        return (int64_t)n;
    }

    while (1)
    {
        uint32_t seq = sched_io_seq();
        rflags = spinlock_acquire_irqsave(&pty->lock);
        if (pty->m2s_count >= vmin)
        {
            spinlock_release_irqrestore(&pty->lock, rflags);
            break;
        }
        if (!pty->master_open)
        {
            int empty = (pty->m2s_count == 0);
            spinlock_release_irqrestore(&pty->lock, rflags);
            if (empty)
                return 0;
            break;
        }
        spinlock_release_irqrestore(&pty->lock, rflags);
        sched_wait_io(seq, 20);
    }

    while (n < size)
    {
        uint8_t ch = 0;
        rflags = spinlock_acquire_irqsave(&pty->lock);
        if (!pty_pop_m2s(pty, &ch))
        {
            spinlock_release_irqrestore(&pty->lock, rflags);
            break;
        }
        spinlock_release_irqrestore(&pty->lock, rflags);
        dst[n++] = ch;
    }
    return (int64_t)n;
}

static int64_t pty_master_read_impl(pty_buf_t *pty, uint8_t *dst, uint32_t size)
{
    uint32_t n = 0;
    while (n < size)
    {
        uint64_t rflags = spinlock_acquire_irqsave(&pty->lock);
        if (pty->s2m_count == 0)
        {
            spinlock_release_irqrestore(&pty->lock, rflags);
            break;
        }
        dst[n++] = pty->s2m_data[pty->s2m_read];
        pty->s2m_read = (pty->s2m_read + 1) % PTY_BUF_SIZE;
        pty->s2m_count--;
        spinlock_release_irqrestore(&pty->lock, rflags);
    }
    return (int64_t)n;
}

static int64_t pty_master_write_impl(pty_buf_t *pty, const uint8_t *src, uint32_t size)
{
    uint32_t written = 0;

    for (uint32_t i = 0; i < size; i++)
    {
        uint8_t ch = src[i];
        uint64_t rflags = spinlock_acquire_irqsave(&pty->lock);
        if (!pty->slave_open)
        {
            spinlock_release_irqrestore(&pty->lock, rflags);
            return written ? (int64_t)written : -1;
        }

        if (pty->iflag & ZEN_IGNCR)
        {
            if (ch == '\r')
            {
                spinlock_release_irqrestore(&pty->lock, rflags);
                written++;
                continue;
            }
        }
        else if ((pty->iflag & ZEN_ICRNL) && ch == '\r')
        {
            ch = '\n';
        }
        else if ((pty->iflag & ZEN_INLCR) && ch == '\n')
        {
            ch = '\r';
        }

        if (pty->lflag & ZEN_ISIG)
        {
            int sig = 0;
            if (pty->cc[ZEN_VINTR] && ch == pty->cc[ZEN_VINTR])
                sig = SIGINT;
            else if (pty->cc[ZEN_VQUIT] && ch == pty->cc[ZEN_VQUIT])
                sig = SIGQUIT;
            else if (pty->cc[ZEN_VSUSP] && ch == pty->cc[ZEN_VSUSP])
                sig = SIGTSTP;
            if (sig)
            {
                if (!(pty->lflag & ZEN_NOFLSH))
                {
                    pty->m2s_read = 0;
                    pty->m2s_write = 0;
                    pty->m2s_count = 0;
                    pty->m2s_ready = 0;
                    pty->eof_pending = 0;
                    pty->esc_state = 0;
                }
                if (pty->lflag & ZEN_ECHO)
                {
                    pty_write_echo(pty, '^');
                    pty_write_echo(pty, (uint8_t)(ch + 64));
                    pty_write_echo(pty, '\r');
                    pty_write_echo(pty, '\n');
                }
                int32_t pg = pty->pgrp;
                spinlock_release_irqrestore(&pty->lock, rflags);
                pty_signal_foreground(pty, pg, sig);
                written++;
                continue;
            }
        }

        if (pty->lflag & ZEN_ICANON)
        {
            uint8_t verase = pty->cc[ZEN_VERASE] ? pty->cc[ZEN_VERASE] : 127;
            uint8_t vkill = pty->cc[ZEN_VKILL] ? pty->cc[ZEN_VKILL] : 21;
            uint8_t veof = pty->cc[ZEN_VEOF] ? pty->cc[ZEN_VEOF] : 4;

            if (pty->esc_state == 1)
            {
                if (ch == '[' || ch == 'O')
                    pty->esc_state = 2;
                else
                    pty->esc_state = 0;
                spinlock_release_irqrestore(&pty->lock, rflags);
                written++;
                continue;
            }
            if (pty->esc_state == 2)
            {
                if (ch >= 0x40 && ch <= 0x7E)
                    pty->esc_state = 0;
                spinlock_release_irqrestore(&pty->lock, rflags);
                written++;
                continue;
            }
            if (ch == 0x1B)
            {
                pty->esc_state = 1;
                spinlock_release_irqrestore(&pty->lock, rflags);
                written++;
                continue;
            }

            if (ch != veof)
                pty->eof_pending = 0;

            if (ch == verase || ch == '\b')
            {
                if (pty_pop_m2s_tail_unready(pty) && (pty->lflag & ZEN_ECHO))
                {
                    if (pty->lflag & ZEN_ECHOE)
                    {
                        pty_write_echo(pty, '\b');
                        pty_write_echo(pty, ' ');
                        pty_write_echo(pty, '\b');
                    }
                    else
                    {
                        pty_write_echo(pty, ch);
                    }
                }
                spinlock_release_irqrestore(&pty->lock, rflags);
                written++;
                continue;
            }

            if (ch == vkill)
            {
                while (pty_pop_m2s_tail_unready(pty))
                {
                }
                if ((pty->lflag & ZEN_ECHO) && (pty->lflag & ZEN_ECHOK))
                    pty_write_echo(pty, '\n');
                spinlock_release_irqrestore(&pty->lock, rflags);
                written++;
                continue;
            }

            if (ch == veof)
            {
                if (pty->m2s_count == pty->m2s_ready)
                    pty->eof_pending = 1;
                else
                    pty->m2s_ready = pty->m2s_count;
                spinlock_release_irqrestore(&pty->lock, rflags);
                written++;
                continue;
            }
        }

        while (!pty_push_m2s(pty, ch))
        {
            if (!pty->slave_open)
            {
                spinlock_release_irqrestore(&pty->lock, rflags);
                return written ? (int64_t)written : -1;
            }
            uint32_t seq = sched_io_seq();
            spinlock_release_irqrestore(&pty->lock, rflags);
            sched_wait_io(seq, 20);
            rflags = spinlock_acquire_irqsave(&pty->lock);
        }

        if ((pty->lflag & ZEN_ICANON) && ch == '\n')
            pty->m2s_ready = pty->m2s_count;
        else if ((pty->lflag & ZEN_ICANON) == 0)
            pty->m2s_ready = pty->m2s_count;

        if (pty->lflag & ZEN_ECHO)
        {
            if (ch == '\n')
            {
                pty_write_echo(pty, '\r');
                pty_write_echo(pty, '\n');
            }
            else if (ch == '\t')
            {
                pty_write_echo(pty, ch);
            }
            else if (ch >= 32 && ch != 127)
            {
                pty_write_echo(pty, ch);
            }
        }

        spinlock_release_irqrestore(&pty->lock, rflags);
        written++;
    }

    return (int64_t)written;
}

static int64_t pty_slave_write_impl(pty_buf_t *pty, const uint8_t *src, uint32_t size)
{
    uint32_t written = 0;

    for (uint32_t i = 0; i < size; i++)
    {
        uint8_t ch = src[i];
        uint64_t rflags = spinlock_acquire_irqsave(&pty->lock);
        int master_open = pty->master_open;
        uint32_t oflag = pty->oflag;
        spinlock_release_irqrestore(&pty->lock, rflags);
        if (!master_open)
            return written ? (int64_t)written : -1;
        if ((oflag & ZEN_OPOST) && (oflag & ZEN_ONLCR) && ch == '\n')
        {
            if (!pty_push_s2m_wait(pty, '\r'))
                break;
        }
        if (!pty_push_s2m_wait(pty, ch))
            break;
        written++;
    }
    return (int64_t)written;
}


static int64_t pty_slave_read(pty_buf_t *pty, uint8_t *dst, uint32_t size)
{
    int64_t r = pty_slave_read_impl(pty, dst, size);
    sched_wake_io();
    return r;
}

static int64_t pty_master_read(pty_buf_t *pty, uint8_t *dst, uint32_t size)
{
    int64_t r = pty_master_read_impl(pty, dst, size);
    sched_wake_io();
    return r;
}

static int64_t pty_master_write(pty_buf_t *pty, const uint8_t *src, uint32_t size)
{
    int64_t r = pty_master_write_impl(pty, src, size);
    sched_wake_io();
    return r;
}

static int64_t pty_slave_write(pty_buf_t *pty, const uint8_t *src, uint32_t size)
{
    int64_t r = pty_slave_write_impl(pty, src, size);
    sched_wake_io();
    return r;
}

static uint64_t syscall_dispatch(uint64_t num, uint64_t arg1, uint64_t arg2, uint64_t arg3, uint64_t arg4, uint64_t arg5, uint64_t frame_ptr);

static spinlock_t user_vm_lock;

static void stat_from_attr(stat_t *st, const vfs_attr_t *a, uint32_t dev)
{
    memset(st, 0, sizeof(*st));
    st->st_mode = a->mode;
    st->st_ino = a->ino;
    st->st_dev = dev;
    st->st_nlink = a->nlink;
    st->st_uid = a->uid;
    st->st_gid = a->gid;
    st->st_size = a->size;
    st->st_blksize = 4096;
    st->st_blocks = (a->size + 511) / 512;
    st->st_atime = a->mtime;
    st->st_mtime = a->mtime;
    st->st_ctime = a->mtime;
}

static fd_entry_t *fsx_entry(int fd)
{
    task_t *cur = sched_current_task();
    if (!cur || !cur->fd_table || fd < 0 || fd >= TASK_MAX_FDS || !cur->fd_table->entries[fd].used)
        return NULL;
    return &cur->fd_table->entries[fd];
}

static const char *fsx_path(int fd)
{
    fd_entry_t *e = fsx_entry(fd);
    if (e && e->type == FD_FILE && e->file)
        return e->file->opath;
    if (e && e->type == FD_DIR && e->dir)
        return e->dir->opath;
    return NULL;
}

static int fsx_wait_lock(const fsx_lock_t *req, int wait)
{
    for (;;)
    {
        int r = fsx_lock_apply(req);
        if (r != -11 || !wait)
            return r;
        if (signal_interrupts(sched_current_task()))
            return -4;
        sched_yield();
    }
}

static int sys_flock(int fd, int op)
{
    fd_entry_t *e = fsx_entry(fd);
    if (!e)
        return -9;
    fsx_lock_t req = {.start = 0, .end = INT64_MAX};
    if (e->type == FD_FILE && e->file)
    {
        req.owner = e->file;
        req.dev = e->file->devid;
        req.ino = e->file->ino;
    }
    else if (e->type == FD_DIR && e->dir)
    {
        req.owner = e->dir;
        req.dev = e->dir->devid;
        req.ino = e->dir->ino;
    }
    else
        return -22;
    switch (op & ~4)
    {
    case 1: req.type = FSX_RD; break;
    case 2: req.type = FSX_WR; break;
    case 8: req.type = FSX_UN; break;
    default: return -22;
    }
    return fsx_wait_lock(&req, !(op & 4));
}

typedef struct
{
    short type;
    short whence;
    int64_t start;
    int64_t len;
    int pid;
} fsx_uflock_t;

static int sys_fcntl_lock(int fd, int cmd, fsx_uflock_t *u)
{
    fd_entry_t *e = fsx_entry(fd);
    if (!e || e->type != FD_FILE || !e->file)
        return -9;
    if (!u || u->type < FSX_RD || u->type > FSX_UN || u->whence < 0 || u->whence > 2)
        return -22;
    int64_t base = 0;
    if (u->whence)
    {
        int64_t cur = vfs_lseek_entry(e, 0, 1);
        base = u->whence == 1 ? cur : vfs_lseek_entry(e, 0, 2);
        vfs_lseek_entry(e, (int32_t)cur, 0);
    }
    int64_t start = base + u->start;
    int64_t end = u->len ? start + u->len - 1 : INT64_MAX;
    if (u->len < 0)
    {
        end = start - 1;
        start += u->len;
    }
    if (start < 0)
        return -22;
    task_t *cur = sched_current_task();
    fsx_lock_t req = {.owner = cur->fd_table, .dev = e->file->devid, .ino = e->file->ino,
                      .start = start, .end = end, .pid = (int)task_tgid(cur), .type = u->type, .posix = 1};
    if (cmd != 0)
        return fsx_wait_lock(&req, cmd == 2);
    fsx_lock_t c;
    if (!fsx_lock_test(&req, &c))
    {
        u->type = FSX_UN;
        return 0;
    }
    u->type = c.type;
    u->whence = 0;
    u->start = c.start;
    u->len = c.end == INT64_MAX ? 0 : c.end - c.start + 1;
    u->pid = c.pid;
    return 0;
}

static int64_t sys_sendfile(int out, int in, int64_t *offset, uint64_t count, uint64_t frame_ptr)
{
    fd_entry_t *ie = fsx_entry(in);
    if (!ie || !fsx_entry(out))
        return -9;
    if (ie->type != FD_FILE && ie->type != FD_SHM)
        return -22;
    int64_t saved = vfs_lseek_entry(ie, 0, 1);
    int64_t pos = offset ? *offset : saved;
    if (pos < 0 || pos > INT32_MAX)
        return -22;
    uint8_t *buf = kmalloc(4096);
    if (!buf)
        return -12;
    int64_t total = 0, err = 0;
    while ((uint64_t)total < count)
    {
        uint64_t chunk = count - total < 4096 ? count - total : 4096;
        vfs_lseek_entry(ie, (int32_t)pos, 0);
        int64_t r = (int64_t)syscall_dispatch(SYSCALL_READ, in, (uint64_t)buf, chunk, 0, 0, frame_ptr);
        if (r <= 0)
        {
            err = r;
            break;
        }
        int64_t w = (int64_t)syscall_dispatch(SYSCALL_WRITE, out, (uint64_t)buf, r, 0, 0, frame_ptr);
        if (w <= 0)
        {
            err = w;
            break;
        }
        pos += w;
        total += w;
        if (w < r)
            break;
    }
    kfree(buf);
    vfs_lseek_entry(ie, (int32_t)(offset ? saved : pos), 0);
    if (offset)
        *offset = pos;
    return total ? total : err;
}

static int sys_inotify_init(int flags)
{
    task_t *cur = sched_current_task();
    if (!cur || !cur->fd_table)
        return -9;
    if (flags & ~(04000 | 02000000))
        return -22;
    int fd = fd_alloc(cur->fd_table);
    if (fd < 0)
        return -24;
    struct inotify_obj *o = inotify_create();
    if (!o)
        return -12;
    fd_entry_t *e = &cur->fd_table->entries[fd];
    memset(e, 0, sizeof(*e));
    e->type = FD_INOTIFY;
    e->inotify = o;
    e->nonblock = !!(flags & 04000);
    e->cloexec = !!(flags & 02000000);
    e->used = 1;
    return fd;
}

typedef struct
{
    uint32_t mask;
    uint32_t mask2;
    char path[512];
    char path2[512];
} fsx_event_t;

static fsx_event_t *fsx_pre(uint64_t num, uint64_t a1, uint64_t a2)
{
    if (!inotify_active())
        return NULL;
    const char *p = NULL, *p2 = NULL;
    uint32_t m = 0, m2 = 0;
    switch (num)
    {
    case SYSCALL_OPEN:
        p = (const char *)a1;
        m = IN_OPEN;
        if (p && (a2 & 0x40) && vfs_stat(p) < 0)
            m2 = IN_CREATE;
        else if (a2 & 0x200)
            m2 = IN_MODIFY;
        break;
    case SYSCALL_CREATE: p = (const char *)a1; m = IN_CREATE; break;
    case SYSCALL_MKDIR: p = (const char *)a1; m = IN_CREATE | IN_ISDIR; break;
    case SYSCALL_DELETE: p = (const char *)a1; m = IN_DELETE; break;
    case SYSCALL_RMDIR: p = (const char *)a1; m = IN_DELETE | IN_ISDIR; break;
    case SYSCALL_CHMOD:
    case SYSCALL_CHOWN:
    case SYSCALL_UTIME: p = (const char *)a1; m = IN_ATTRIB; break;
    case SYSCALL_SYMLINK:
    case SYSCALL_LINK: p = (const char *)a2; m = IN_CREATE; break;
    case SYSCALL_RENAME:
        p = (const char *)a1;
        p2 = (const char *)a2;
        m = IN_MOVED_FROM;
        m2 = IN_MOVED_TO;
        break;
    case SYSCALL_WRITE:
    case SYSCALL_FTRUNCATE: p = fsx_path((int)a1); m = IN_MODIFY; break;
    case SYSCALL_CLOSE:
    {
        p = fsx_path((int)a1);
        fd_entry_t *e = fsx_entry((int)a1);
        if (p)
            m = e->type == FD_FILE && (e->file->flags & 3) ? IN_CLOSE_WRITE : IN_CLOSE_NOWRITE;
        break;
    }
    }
    if (!p || !m)
        return NULL;
    fsx_event_t *ev = kmalloc(sizeof(*ev));
    if (!ev)
        return NULL;
    ev->mask = m;
    ev->mask2 = m2;
    vfs_resolve_abs(p, ev->path, sizeof(ev->path));
    ev->path2[0] = '\0';
    if (p2)
        vfs_resolve_abs(p2, ev->path2, sizeof(ev->path2));
    return ev;
}

static void fsx_post(uint64_t num, fsx_event_t *ev, int64_t ret)
{
    static uint32_t cookie;
    if (ret >= 0)
    {
        if (num == SYSCALL_RENAME)
        {
            uint32_t c = __atomic_add_fetch(&cookie, 1, __ATOMIC_SEQ_CST);
            inotify_emit(ev->path, ev->mask, c);
            inotify_emit(ev->path2, ev->mask2, c);
        }
        else if (num == SYSCALL_OPEN)
        {
            if (ev->mask2)
                inotify_emit(ev->path, ev->mask2, 0);
            inotify_emit(ev->path, ev->mask, 0);
        }
        else
            inotify_emit(ev->path, ev->mask, 0);
    }
    kfree(ev);
}

static int uptr(task_t *t, uint64_t a, uint64_t len, int write)
{
    if (!a || !len)
        return 1;
    if (a < PAGE_SIZE || a >= USER_SPACE_END || len > USER_SPACE_END - a)
        return 0;
    for (uint64_t p = a & ~(uint64_t)(PAGE_SIZE - 1); p < a + len; p += PAGE_SIZE)
    {
        uint64_t e = vm_get_pte(t->pml4, p);
        if (!(e & (PAGE_PRESENT | PAGE_LAZY)) || (e & PAGE_PROTNONE) || !(e & PAGE_USER))
            return 0;
        if (write && !(e & (PAGE_WRITABLE | PAGE_COW)))
            return 0;
    }
    return 1;
}

static int ustr(task_t *t, uint64_t a, uint64_t max)
{
    if (!a)
        return 1;
    for (uint64_t i = 0; i < max; i++)
    {
        if ((!i || !((a + i) & (PAGE_SIZE - 1))) && !uptr(t, a + i, 1, 0))
            return 0;
        if (!((const char *)a)[i])
            return 1;
    }
    return 1;
}

static int uvec(task_t *t, uint64_t a, uint64_t max)
{
    for (uint64_t i = 0; a && i < max; i++, a += sizeof(uint64_t))
    {
        if (!uptr(t, a, sizeof(uint64_t), 0))
            return 0;
        uint64_t s = *(const uint64_t *)a;
        if (!s)
            break;
        if (!ustr(t, s, 131072))
            return 0;
    }
    return 1;
}

static int umsg(task_t *t, uint64_t a, int recv)
{
    if (!a)
        return 1;
    if (!uptr(t, a, sizeof(zen_unix_msg_t), recv))
        return 0;
    zen_unix_msg_t m = *(const zen_unix_msg_t *)a;
    if (m.iovlen > 1024 || !uptr(t, m.iov, m.iovlen * 16, 0))
        return 0;
    const uint64_t *iov = (const uint64_t *)m.iov;
    for (uint64_t i = 0; iov && i < m.iovlen; i++)
        if (!uptr(t, iov[2 * i], iov[2 * i + 1], recv))
            return 0;
    return uptr(t, m.fds, (uint64_t)m.nfds * 4, recv) && uptr(t, m.name, m.namelen, recv);
}

#define CAP(v, m) ((uint64_t)(v) > (m) ? (uint64_t)(m) : (uint64_t)(v))
#define S(a) ustr(t, a, 4096)
#define R(a, n) uptr(t, a, n, 0)
#define W(a, n) uptr(t, a, n, 1)

static int syscall_args_ok(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5)
{
    task_t *t = sched_current_task();
    if (!t || t->is_kernel_task)
        return 1;
    switch (num)
    {
    case SYSCALL_EXEC:
        return S(a1) && uvec(t, a3, CAP(a2, 4096)) && uvec(t, a4, 4096);
    case SYSCALL_SPAWN:
        return S(a1) && uvec(t, a3, CAP(a2, 4096));
    case SYSCALL_LS:
    case SYSCALL_GETCWD: return W(a1, a2);
    case SYSCALL_PRINTS: return ustr(t, a1, CAP(a2, 4096));
    case SYSCALL_OPEN:
    case SYSCALL_CREATE:
    case SYSCALL_DELETE:
    case SYSCALL_ACCESS:
    case SYSCALL_CHDIR:
    case SYSCALL_MKDIR:
    case SYSCALL_RMDIR:
    case SYSCALL_OPENDIR:
    case SYSCALL_UTIME:
    case SYSCALL_LOG:
    case SYSCALL_CHMOD:
    case SYSCALL_CHOWN:
    case SYSCALL_SOCKET_CREATE:
    case SYSCALL_SOCKET_EXISTS: return S(a1);
    case SYSCALL_SHM_CLOSE: return S(a1) && shm_name_ok((const char *)a1);
    case SYSCALL_SOCKET_DELETE: return S(a1) && socket_name_ok((const char *)a1);
    case SYSCALL_SOCKET_CLOSE:
    case SYSCALL_SOCKET_AVAILABLE: return socket_handle_ok((const socket_file_t *)a1);
    case SYSCALL_RENAME:
    case SYSCALL_SYMLINK:
    case SYSCALL_LINK: return S(a1) && S(a2);
    case SYSCALL_INOTIFY_ADD:
    case SYSCALL_INOTIFY_RM: return num == SYSCALL_INOTIFY_RM || S(a2);
    case SYSCALL_FCNTL_LOCK: return W(a3, sizeof(fsx_uflock_t));
    case SYSCALL_SENDFILE: return W(a3, 8);
    case SYSCALL_READ: return W(a2, a3);
    case SYSCALL_WRITE: return R(a2, a3);
    case SYSCALL_STATFS: return S(a1) && W(a2, sizeof(statfs_t));
    case SYSCALL_FSTATFS: return W(a2, sizeof(statfs_t));
    case SYSCALL_PRCTL: return a1 == 15 ? ustr(t, a2, 16) : a1 == 16 ? W(a2, 16) : 1;
    case SYSCALL_SYSINFO: return W(a1, sizeof(sysinfo_t));
    case SYSCALL_SCHED_GETAFFINITY: return W(a3, CAP(a2, 128));
    case SYSCALL_SCHED_SETAFFINITY: return R(a3, CAP(a2, 128));
    case SYSCALL_READLINK: return S(a1) && W(a2, a3);
    case SYSCALL_LSTAT:
    case SYSCALL_STAT: return S(a1) && W(a2, sizeof(stat_t));
    case SYSCALL_FSTAT: return W(a2, sizeof(stat_t));
    case SYSCALL_MMAP_FD: return R(a1, sizeof(zen_mmap_fd_args_t));
    case SYSCALL_GETTIMEOFDAY: return W(a1, sizeof(timeval_t)) && W(a2, 8);
    case SYSCALL_CLOCK_GETTIME: return W(a2, sizeof(timespec_t));
    case SYSCALL_NANOSLEEP: return R(a1, sizeof(timespec_t));
    case SYSCALL_SOCKET_OPEN: return S(a1) && socket_name_ok((const char *)a1) && W(a2, 8);
    case SYSCALL_SOCKET_READ: return socket_handle_ok((const socket_file_t *)a1) && W(a2, a3) && W(a4, 4);
    case SYSCALL_SOCKET_WRITE: return socket_handle_ok((const socket_file_t *)a1) && R(a2, a3);
    case SYSCALL_UNAME: return W(a1, sizeof(utsname_t));
    case SYSCALL_GET_FRAMEBUFFER: return W(a1, sizeof(fb_info_t));
    case SYSCALL_WAIT_PID: return W(a2, 4);
    case SYSCALL_LIST_TASKS: return W(a1, CAP(a2, 4096) * sizeof(task_info_t));
    case SYSCALL_PIPE:
    case SYSCALL_PTY_OPEN: return W(a1, 8);
    case SYSCALL_UNIX_SOCKETPAIR: return W(a3, 8);
    case SYSCALL_READDIR: return W(a2, sizeof(zen_dirent_t));
    case SYSCALL_CONNECT: return R(a2, sizeof(zen_sockaddr_in_t));
    case SYSCALL_SEND: return R(a2, a3);
    case SYSCALL_RECV: return W(a2, a3);
    case SYSCALL_GETSOCKOPT: return W(a4, 4) && W(a5, 4);
    case SYSCALL_SCHED_SETSCHEDULER: return R(a3, 4);
    case SYSCALL_POLL: return W(a1, CAP(a2, 1024) * sizeof(pollfd_t));
    case SYSCALL_SETITIMER: return R(a2, 32) && W(a3, 32);
    case SYSCALL_PING: return R(a1, 4);
    case SYSCALL_GETHOSTBYNAME: return S(a1) && W(a2, 4);
    case SYSCALL_FUTEX: return R(a1, 4) && ((a2 & 127) || R(a4, sizeof(timespec_t)));
    case SYSCALL_IOCTL: return a3 < USER_SPACE_START || R(a3, 4);
    case SYSCALL_SHM_CREATE: return S(a1) && shm_name_ok((const char *)a1) && W(a3, sizeof(shm_info_t));
    case SYSCALL_SHM_OPEN: return S(a1) && shm_name_ok((const char *)a1) && W(a2, sizeof(shm_info_t));
    case SYSCALL_UNIX_BIND:
    case SYSCALL_UNIX_CONNECT: return R(a2, sizeof(sa_un_t));
    case SYSCALL_UNIX_ACCEPT: return W(a2, sizeof(sa_un_t)) && W(a3, 4);
    case SYSCALL_UNIX_SEND: return R(a2, a3) && R(a4, sizeof(sa_un_t));
    case SYSCALL_UNIX_RECV: return W(a2, a3) && W(a4, sizeof(sa_un_t)) && W(a5, 4);
    case SYSCALL_UNIX_SENDMSG: return umsg(t, a2, 0);
    case SYSCALL_UNIX_RECVMSG: return umsg(t, a2, 1);
    case SYSCALL_GETSOCKNAME:
    case SYSCALL_GETPEERNAME: return W(a2, CAP(a3, sizeof(sa_un_t))) && W(a4, 4);
    case SYSCALL_EPOLL_CTL: return R(a4, sizeof(zen_epoll_event_t));
    case SYSCALL_EPOLL_WAIT: return W(a2, CAP(a3, EPOLL_MAX_ITEMS) * sizeof(zen_epoll_event_t));
    case SYSCALL_ARCH_PRCTL: return a2 < USER_SPACE_END;
    case SYSCALL_MPROTECT: return a1 >= PAGE_SIZE && a1 < USER_SPACE_END && a2 <= USER_SPACE_END - a1;
    case SYSCALL_MMAP: return a2 < USER_SPACE_END && a1 < USER_SPACE_END;
    default: return 1;
    }
}

#undef CAP
#undef S
#undef R
#undef W

uint64_t syscall_handler(uint64_t num, uint64_t arg1, uint64_t arg2, uint64_t arg3, uint64_t arg4, uint64_t arg5, uint64_t frame_ptr)
{
    uint64_t ret;
    if (!syscall_args_ok(num, arg1, arg2, arg3, arg4, arg5))
        return (uint64_t)-14;
    if (num == SYSCALL_MMAP || num == SYSCALL_MUNMAP || num == SYSCALL_MPROTECT ||
        num == SYSCALL_BRK || num == SYSCALL_SBRK || num == SYSCALL_MLOCK ||
        num == SYSCALL_MMAP_FD || num == SYSCALL_MREMAP || num == SYSCALL_MADVISE)
    {
        uint64_t fl = spinlock_acquire_irqsave(&user_vm_lock);
        ret = syscall_dispatch(num, arg1, arg2, arg3, arg4, arg5, frame_ptr);
        spinlock_release_irqrestore(&user_vm_lock, fl);
    }
    else
    {
        fsx_event_t *ev = fsx_pre(num, arg1, arg2);
        ret = syscall_dispatch(num, arg1, arg2, arg3, arg4, arg5, frame_ptr);
        if (ev)
            fsx_post(num, ev, (int64_t)ret);
    }
    if (num != SYSCALL_SIGRETURN && frame_ptr)
    {
        task_t *cur = sched_current_task();
        if (cur && cur->sig_pending)
            signal_deliver_on_return(cur, (uint64_t *)frame_ptr, &ret);
    }
    return ret;
}

static uint64_t syscall_dispatch(uint64_t num, uint64_t arg1, uint64_t arg2, uint64_t arg3, uint64_t arg4, uint64_t arg5, uint64_t frame_ptr)
{
    switch (num)
    {
    case SYSCALL_EXEC:
    {
        const char *filename = (const char *)arg1;
        int argc = (int)arg2;
        char **argv = (char **)arg3;
        char **envp = (char **)arg4;
        if (!filename)
            return -1;
        return elf_execve_replace(filename, argc, argv, envp);
    }

    case SYSCALL_SPAWN:
    {
        const char *filename = (const char *)arg1;
        int argc = (int)arg2;
        char **argv = (char **)arg3;
        task_t *current = sched_current_task();
        if (!filename || !current)
            return -1;
        return (uint64_t)(int64_t)elf_spawn(filename, argc, argv, current);
    }

    case SYSCALL_EXIT:
    {
        task_t *current = sched_current_task();
        if (current)
        {
            current->exit_code = (int)arg1;
            if (arg1)
                log("%s pid %d exit %d", 2, 0, current->exe, (int)current->pid, (int)arg1);
            current->state = TASK_DEAD;
        }
        sched_yield();
        return 0;
    }

    case SYSCALL_THREAD_EXIT:
    {
        task_t *current = sched_current_task();
        if (current)
        {
            current->exit_code = (int)arg1;
            current->clean_exit = 1;
            current->state = TASK_DEAD;
        }
        sched_yield();
        return 0;
    }

    case SYSCALL_CLONE_THREAD:
        return (uint64_t)(int64_t)sched_clone_thread(arg1, arg2, arg3);

    case SYSCALL_GETTID:
    {
        task_t *current = sched_current_task();
        return current ? current->pid : 0;
    }

    case SYSCALL_TGKILL:
    {
        int sig = (int)arg3;
        if (sig < 0 || sig >= NSIG)
            return (uint64_t)(int64_t)-22;
        if (sig == 0)
            return 0;
        if (perm_signal(arg2))
            return (uint64_t)(int64_t)-1;
        return sched_signal(arg2, sig) == 0 ? 0 : (uint64_t)(int64_t)-3;
    }

    case SYSCALL_GETPID:
    {
        task_t *current = sched_current_task();
        return current ? task_tgid(current) : 0;
    }

    case SYSCALL_GETPPID:
    {
        task_t *current = sched_current_task();
        if (!current || current->parent_pid == TASK_NO_PARENT)
            return 1;
        return current->parent_pid;
    }

    case SYSCALL_YIELD:
    {
        sched_yield();
        return 0;
    }

    case SYSCALL_LS:
    {
        char *buf = (char *)arg1;
        size_t buf_size = (size_t)arg2;
        if (!buf || buf_size == 0)
            return -1;
        return vfs_list(buf, buf_size);
    }

    case SYSCALL_GETKEY:
        return (uint64_t)get_key();

    case SYSCALL_PRINTS:
    {
        const char *str = (const char *)arg1;
        uint32_t len = arg2;
        if (!str || len > 4096)
            return -1;
        for (uint32_t i = 0; i < len && str[i]; i++)
        {
            printc(str[i]);
        }
        return 0;
    }

    case SYSCALL_MOUSE_X:
        return mouse_x();

    case SYSCALL_MOUSE_Y:
        return mouse_y();

    case SYSCALL_MOUSE_BTN:
        return mouse_button();

    case SYSCALL_MOUSE_SET_POS:
        mouse_set_pos((uint32_t)arg1, (uint32_t)arg2);
        return 0;

    case SYSCALL_SPEAKER:
        speaker_play((uint32_t)arg1);
        return 0;

    case SYSCALL_SPEAKER_OFF:
        speaker_pause();
        return 0;

    case SYSCALL_FCHDIR:
    {
        fd_entry_t *e = fsx_entry((int)arg1);
        if (!e)
            return -9;
        if (e->type != FD_DIR || !e->dir || !e->dir->opath)
            return -20;
        return vfs_chdir(e->dir->opath) == 0 ? 0 : -2;
    }

    case SYSCALL_FLOCK:
        return sys_flock((int)arg1, (int)arg2);

    case SYSCALL_FCNTL_LOCK:
        return sys_fcntl_lock((int)arg1, (int)arg2, (fsx_uflock_t *)arg3);

    case SYSCALL_SENDFILE:
        return sys_sendfile((int)arg1, (int)arg2, (int64_t *)arg3, arg4, frame_ptr);

    case SYSCALL_INOTIFY_INIT:
        return sys_inotify_init((int)arg1);

    case SYSCALL_INOTIFY_ADD:
    case SYSCALL_INOTIFY_RM:
    {
        fd_entry_t *e = fsx_entry((int)arg1);
        if (!e)
            return -9;
        if (e->type != FD_INOTIFY)
            return -22;
        if (num == SYSCALL_INOTIFY_RM)
            return inotify_remove(e->inotify, (int)arg2);
        const char *path = (const char *)arg2;
        uint32_t mask = (uint32_t)arg3;
        if (!path || !(mask & 0xfff))
            return -22;
        if (vfs_stat(path) < 0)
            return -2;
        char abs[512];
        vfs_resolve_abs(path, abs, sizeof(abs));
        if (mask & IN_ONLYDIR)
        {
            fd_entry_t tmp;
            memset(&tmp, 0, sizeof(tmp));
            if (vfs_opendir_entry(abs, &tmp) < 0)
                return -20;
            vfs_closedir_entry(&tmp);
        }
        return inotify_add(e->inotify, abs, mask);
    }

    case SYSCALL_OPEN:
    {
        const char *filename = (const char *)arg1;
        int flags = (int)arg2;
        if (!filename)
            return -22;
        {
            int pr = perm_open(filename, flags);
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -9;

        if (flags & 0200000)
        {
            if (vfs_stat(filename) < 0)
                return -2;
            int fd = fd_alloc(cur->fd_table);
            if (fd < 0)
                return -24;
            fd_entry_t *e = &cur->fd_table->entries[fd];
            if (vfs_opendir_entry(filename, e) < 0)
                return -20;
            return fd;
        }

        int exists = vfs_stat(filename) == 0;
        if ((flags & 0x40) && (flags & 0x80) && exists)
            return -17;

        int write_mode = 0;
        if (flags & 0x01)
            write_mode = 1;
        if (flags & 0x02)
            write_mode = 1;
        if (flags & 0x200)
            write_mode = 2;
        if ((flags & 0x40) && !exists)
        {
            if (vfs_create(filename) < 0)
                return -2;
            exists = 1;
        }
        if (!exists)
            return -2;
        int fd = fd_alloc(cur->fd_table);
        if (fd < 0)
            return -24;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (vfs_open_entry(filename, write_mode, e) < 0)
        {
            fd_entry_t dir_tmp;
            memset(&dir_tmp, 0, sizeof(dir_tmp));
            if (vfs_opendir_entry(filename, &dir_tmp) == 0)
            {
                vfs_closedir_entry(&dir_tmp);
                return -21;
            }
            return -2;
        }
        if (e->type == FD_FILE && e->file)
            e->file->flags = flags & ~(0x40 | 0x80 | 0x200 | 02000000);
        return fd;
    }

    case SYSCALL_READ:
    {
        int fd = (int)arg1;
        void *buffer = (void *)arg2;
        uint32_t size = (uint32_t)arg3;
        if (!buffer)
            return -22;
        task_t *cur = sched_current_task();
        fd_entry_t *e = NULL;
        if (cur && cur->fd_table && fd >= 0 && fd < TASK_MAX_FDS)
        {
            fd_entry_t *cand = &cur->fd_table->entries[fd];
            if (cand->used)
                e = cand;
        }
        if (fd == 0 && !e)
            return console_read_fallback(buffer, size);
        if (!e)
            return -9;
        if (e->type == FD_STDIO)
        {
            if (e->stdio_fd == 0)
                return console_read_fallback(buffer, size);
            return -9;
        }
        if (e->type == FD_INOTIFY)
        {
            for (;;)
            {
                int n = inotify_read(e->inotify, buffer, size);
                if (n != -11 || e->nonblock)
                    return n;
                if (signal_interrupts(cur))
                    return -4;
                sched_yield();
            }
        }
        if (e->type == FD_PTY_SLAVE)
        {
            return pty_slave_read(e->pty, (uint8_t *)buffer, size);
        }
        if (e->type == FD_PTY_MASTER)
        {
            return pty_master_read(e->pty, (uint8_t *)buffer, size);
        }
        if (e->type == FD_INET_SOCK)
            return zsock_recv(e->isock, buffer, size);
        if (e->type == FD_UNIX_SOCK)
        {
            int r = unix_sock_read(e->usock, buffer, size);
            return r < 0 ? -11 : r;
        }
        if (e->type == FD_EVENTFD)
        {
            if (size < 8)
                return -22;
            uint64_t val = 0;
            int64_t er = eventfd_obj_read(e->eventfd, &val, e->nonblock);
            if (er < 0)
                return er;
            memcpy(buffer, &val, 8);
            return 8;
        }
        if (e->type == FD_PIPE_READ)
        {
            uint8_t *cbuf = (uint8_t *)buffer;
            uint32_t n = 0;
            while (n < size)
            {
                uint32_t seq = sched_io_seq();
                uint64_t rflags = spinlock_acquire_irqsave(&e->pipe->lock);
                if (e->pipe->count == 0)
                {
                    int write_closed = e->pipe->write_closed;
                    spinlock_release_irqrestore(&e->pipe->lock, rflags);
                    if (write_closed || n > 0)
                        break;
                    if (e->nonblock)
                        return -11;
                    sched_wait_io(seq, 20);
                    continue;
                }
                uint32_t chunk = size - n;
                if (chunk > e->pipe->count)
                    chunk = e->pipe->count;
                n += pipe_read_locked(e->pipe, cbuf + n, chunk);
                e->pipe->count -= chunk;
                spinlock_release_irqrestore(&e->pipe->lock, rflags);
                sched_wake_io();
            }
            return (int64_t)n;
        }
        if (e->type == FD_DEV)
        {
            struct dev_entry *d = e->dev_ops;
            if (!d || !d->read)
                return 0;
            uint8_t *kbuf = (uint8_t *)kmalloc(4096);
            if (!kbuf)
                return -12;
            uint32_t total = 0;
            while (total < size)
            {
                uint32_t chunk = size - total;
                if (chunk > 4096)
                    chunk = 4096;
                uint32_t got = 0;
                d->read(kbuf, chunk, &got);
                if (got == 0)
                    break;
                if (vm_copy_to_user((uint8_t *)buffer + total, kbuf, got) < 0)
                {
                    kfree(kbuf);
                    return -14;
                }
                total += got;
            }
            kfree(kbuf);
            return (int64_t)total;
        }
        if (e->type != FD_FILE && e->type != FD_SHM)
            return e->type == FD_DIR ? -21 : -9;
        if (size == 0)
            return 0;
        uint8_t *ubuf = (uint8_t *)buffer;

        uint32_t kcap = size > 4096 ? (uint32_t)(254 * 512) : 4096;
        uint8_t *kbuf = (uint8_t *)kmalloc(kcap);
        if (!kbuf && kcap > 4096)
        {
            kcap = 4096;
            kbuf = (uint8_t *)kmalloc(kcap);
        }
        if (!kbuf)
            return -12;
        uint32_t total = 0;
        while (total < size)
        {
            uint32_t chunk = size - total;
            if (chunk > kcap)
                chunk = kcap;
            uint32_t bytes_read = 0;
            int ret = vfs_read_entry(e, kbuf, chunk, &bytes_read);
            if (ret < 0)
            {
                kfree(kbuf);
                return (total > 0) ? (int64_t)total : -5;
            }
            if (bytes_read == 0)
                break;
            if (vm_copy_to_user(ubuf + total, kbuf, bytes_read) < 0)
            {
                kfree(kbuf);
                return -14;
            }
            total += bytes_read;
            if (bytes_read < chunk)
                break;
            if (total < size)
                sched_yield();
        }
        kfree(kbuf);
        return (int64_t)total;
    }

    case SYSCALL_WRITE:
    {
        int fd = (int)arg1;
        const void *buffer = (const void *)arg2;
        uint32_t size = (uint32_t)arg3;
        if (!buffer)
            return -22;
        task_t *cur = sched_current_task();
        fd_entry_t *e = NULL;
        if (cur && cur->fd_table && fd >= 0 && fd < TASK_MAX_FDS)
        {
            fd_entry_t *cand = &cur->fd_table->entries[fd];
            if (cand->used)
                e = cand;
        }
        if ((fd == 1 || fd == 2) && !e)
        {
            const char *p = (const char *)buffer;
            for (uint32_t i = 0; i < size; i++)
            {
                printc(p[i]);
                //serial_write_char(p[i]);
            }
            return (int64_t)size;
        }
        if (!e)
            return -9;
        if (e->type == FD_STDIO)
        {
            if (e->stdio_fd == 1 || e->stdio_fd == 2)
            {
                const char *p = (const char *)buffer;
                for (uint32_t i = 0; i < size; i++)
                    printc(p[i]);
                return (int64_t)size;
            }
            return -9;
        }
        if (e->type == FD_PTY_SLAVE)
        {
            return pty_slave_write(e->pty, (const uint8_t *)buffer, size);
        }
        if (e->type == FD_PTY_MASTER)
        {
            return pty_master_write(e->pty, (const uint8_t *)buffer, size);
        }
        if (e->type == FD_INET_SOCK)
            return zsock_send(e->isock, buffer, size);
        if (e->type == FD_UNIX_SOCK)
        {
            int r = unix_sock_write(e->usock, buffer, size);
            return r < 0 ? -32 : r;
        }
        if (e->type == FD_EVENTFD)
        {
            if (size < 8)
                return -22;
            uint64_t val;
            memcpy(&val, buffer, 8);
            return eventfd_obj_write(e->eventfd, val, e->nonblock);
        }
        if (e->type == FD_PIPE_WRITE)
        {
            const uint8_t *cbuf = (const uint8_t *)buffer;
            uint32_t total = 0;
            while (total < size)
            {
                while (1)
                {
                    uint32_t seq = sched_io_seq();
                    uint64_t rflags = spinlock_acquire_irqsave(&e->pipe->lock);
                    if (e->pipe->read_closed)
                    {
                        spinlock_release_irqrestore(&e->pipe->lock, rflags);
                        if (!total)
                            sched_signal(cur->pid, 13);
                        return total ? (int64_t)total : -32;
                    }
                    uint32_t space = 4096 - e->pipe->count;
                    if (space)
                    {
                        uint32_t chunk = size - total;
                        if (chunk > space)
                            chunk = space;
                        total += pipe_write_locked(e->pipe, cbuf + total, chunk);
                        e->pipe->count += chunk;
                        spinlock_release_irqrestore(&e->pipe->lock, rflags);
                        sched_wake_io();
                        break;
                    }
                    spinlock_release_irqrestore(&e->pipe->lock, rflags);
                    if (e->nonblock)
                        return total ? (int64_t)total : -11;
                    sched_wait_io(seq, 20);
                }
            }
            return (int64_t)total;
        }
        if (e->type == FD_DEV)
        {
            struct dev_entry *d = e->dev_ops;
            if (!d || !d->write)
                return -9;
            if (d->write(buffer, size) < 0)
                return -5;
            return (int64_t)size;
        }
        if (e->type != FD_FILE && e->type != FD_SHM)
            return e->type == FD_DIR ? -21 : -9;
        if (size == 0)
            return 0;
        const uint8_t *ubuf = (const uint8_t *)buffer;
        uint8_t *kbuf = (uint8_t *)kmalloc(4096);
        if (!kbuf)
            return -12;
        uint32_t total = 0;
        while (total < size)
        {
            uint32_t chunk = size - total;
            if (chunk > 4096)
                chunk = 4096;
            memcpy(kbuf, ubuf + total, chunk);
            int ret = vfs_write_entry(e, kbuf, chunk);
            if (ret < 0)
            {
                kfree(kbuf);
                return (total > 0) ? (int64_t)total : -5;
            }
            total += chunk;
            if (total < size)
                sched_yield();
        }
        kfree(kbuf);
        return (int64_t)total;
    }

    case SYSCALL_CLOSE:
    {
        int fd = (int)arg1;
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -9;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        if (fd < 3 && !cur->fd_table->entries[fd].used)
            return 0;
        if (!cur->fd_table->entries[fd].used)
            return -9;
        return fd_close(cur->fd_table, fd);
    }

    case SYSCALL_LSEEK:
    {
        int fd = (int)arg1;
        int32_t offset = (int32_t)arg2;
        int whence = (int)arg3;
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -9;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        if (fd == 0 || fd == 1 || fd == 2)
            return -29;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used)
            return -9;
        if (e->type != FD_FILE && e->type != FD_SHM && !(e->type == FD_PIPE_READ && e->pipe && e->pipe->is_proc))
            return -29;
        return vfs_lseek_entry(e, offset, whence);
    }

    case SYSCALL_CREATE:
    {
        const char *filename = (const char *)arg1;
        if (!filename)
            return -22;
        {
            int pr = perm_create(filename, 1);
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        if (vfs_stat(filename) == 0)
            return -17;
        return vfs_create(filename) < 0 ? -2 : 0;
    }

    case SYSCALL_DELETE:
    {
        const char *filename = (const char *)arg1;
        if (!filename)
            return -22;
        {
            int pr = perm_remove(filename);
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        int ret = vfs_delete(filename);
        if (ret == 0)
            return 0;
        fd_entry_t tmp;
        memset(&tmp, 0, sizeof(tmp));
        if (vfs_opendir_entry(filename, &tmp) == 0)
        {
            vfs_closedir_entry(&tmp);
            return -21;
        }
        return -2;
    }

    case SYSCALL_RENAME:
    {
        const char *old_path = (const char *)arg1;
        const char *new_path = (const char *)arg2;
        if (!old_path || !new_path)
            return -22;
        {
            int pr = vfs_stat(new_path) == 0 ? perm_remove(new_path) : perm_create(new_path, 0);
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        {
            int pr = perm_remove(old_path);
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        int ret = vfs_rename(old_path, new_path);
        if (ret == 0 || ret < -1)
            return ret;
        return vfs_stat(old_path) < 0 ? -2 : -5;
    }

    case SYSCALL_FTRUNCATE:
    {
        int fd = (int)arg1;
        uint32_t size = (uint32_t)arg2;
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -9;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (e->used && e->type == FD_SHM)
            return shm_obj_resize(e->shm, size);
        if (!e->used || e->type != FD_FILE)
            return -9;
        return vfs_truncate_entry(e, size) < 0 ? -5 : 0;
    }

    case SYSCALL_FSYNC:
    {
        int fd = (int)arg1;
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -9;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_FILE)
            return -9;
        return vfs_sync_entry(e) < 0 ? -5 : 0;
    }

    case SYSCALL_STATFS:
    {
        const char *path = (const char *)arg1;
        statfs_t *buf = (statfs_t *)arg2;
        if (!path || !buf)
            return -22;

        vfs_statfs_t st;
        memset(&st, 0, sizeof(st));
        if (vfs_statfs(path, &st) < 0)
            return -2;

        memset(buf, 0, sizeof(*buf));
        buf->f_type = st.f_type;
        buf->f_bsize = st.f_bsize;
        buf->f_blocks = st.f_blocks;
        buf->f_bfree = st.f_bfree;
        buf->f_bavail = st.f_bavail;
        buf->f_files = st.f_files;
        buf->f_ffree = st.f_ffree;
        buf->f_fsid = st.f_fsid;
        buf->f_namelen = st.f_namelen;
        buf->f_frsize = st.f_frsize;
        buf->f_flags = st.f_flags;
        return 0;
    }

    case SYSCALL_FSTATFS:
    {
        int fd = (int)arg1;
        statfs_t *buf = (statfs_t *)arg2;
        if (!buf)
            return -22;

        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table || fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used)
            return -9;

        memset(buf, 0, sizeof(*buf));
        if (e->type == FD_FILE || e->type == FD_DIR)
        {
            uint64_t bsize = 0, blocks = 0, free_blocks = 0;
            vfs_statfs_t root;
            if (vfs_statfs("/", &root) < 0)
                return -5;
            bsize = root.f_bsize;
            blocks = root.f_blocks;
            free_blocks = root.f_bfree;
            buf->f_type = root.f_type;
            buf->f_bsize = bsize;
            buf->f_frsize = bsize;
            buf->f_blocks = blocks;
            buf->f_bfree = free_blocks;
            buf->f_bavail = free_blocks;
            buf->f_fsid = 0;
            buf->f_namelen = 255;
            return 0;
        }
        if (e->type == FD_DEV || e->type == FD_PTY_MASTER || e->type == FD_PTY_SLAVE)
        {
            buf->f_type = 0xDEAF;
            buf->f_bsize = 4096;
            buf->f_frsize = 4096;
            buf->f_namelen = 255;
            return 0;
        }
        return -95;
    }

    case SYSCALL_PRCTL:
    {
        int option = (int)arg1;
        task_t *cur = sched_current_task();
        if (!cur)
            return -3;

        switch (option)
        {
        case ZEN_PR_GET_NAME:
        {
            char *name = (char *)arg2;
            if (!name)
                return -22;
            strncpy(name, cur->name, 15);
            name[15] = '\0';
            return 0;
        }
        case ZEN_PR_SET_NAME:
        {
            const char *name = (const char *)arg2;
            if (!name)
                return -22;
            strncpy(cur->name, name, sizeof(cur->name) - 1);
            cur->name[sizeof(cur->name) - 1] = '\0';
            return 0;
        }
        case ZEN_PR_GET_NO_NEW_PRIVS:
            return 0;
        case ZEN_PR_SET_NO_NEW_PRIVS:
            return 0;
        case ZEN_PR_CAPBSET_READ:
        case ZEN_PR_CAPBSET_DROP:
        case ZEN_PR_CAP_AMBIENT:
            return 0;
        default:
            return -38;
        }
    }

    case SYSCALL_SYSINFO:
    {
        sysinfo_t *info = (sysinfo_t *)arg1;
        if (!info)
            return -22;
        memset(info, 0, sizeof(*info));
        info->uptime = (int64_t)(hpet_monotonic_ns() / 1000000000ULL);
        info->totalram = get_total_memory();
        info->freeram = get_free_memory();
        info->mem_unit = 1;
        info->procs = (uint16_t)sched_task_count();
        sched_loadavg(info->loads);
        return 0;
    }

    case SYSCALL_CPUSTAT:
    {
        cpustat_t *cs = (cpustat_t *)arg1;
        task_t *cur = sched_current_task();
        if (!cs || !cur || !user_range_mapped(cur, (uint64_t)cs, sizeof(*cs)))
            return -14;
        memset(cs, 0, sizeof(*cs));
        cs->ncpu = sched_cpu_count();
        for (uint32_t i = 0; i < cs->ncpu; i++)
            cs->busy_pct[i] = sched_cpu_busy_pct(i);
        return 0;
    }

    case SYSCALL_SCHED_GETAFFINITY:
    {
        pid_t pid = (pid_t)arg1;
        size_t cpusetsize = (size_t)arg2;
        uint8_t *mask = (uint8_t *)arg3;
        if (!mask || cpusetsize == 0 || cpusetsize > 128)
            return -22;
        if (pid < 0)
            return -3;
        memset(mask, 0, cpusetsize);
        uint32_t cpu_count = sched_cpu_count();
        if (cpu_count > cpusetsize * 8)
            return -22;
        size_t max_bits = cpusetsize * 8;
        for (uint32_t i = 0; i < cpu_count && i < max_bits; i++)
            mask[i / 8] |= (uint8_t)(1U << (i % 8));
        return 0;
    }

    case SYSCALL_SCHED_SETAFFINITY:
    {
        pid_t pid = (pid_t)arg1;
        size_t cpusetsize = (size_t)arg2;
        const uint8_t *mask = (const uint8_t *)arg3;
        task_t *cur = sched_current_task();
        if (!cur || !mask || cpusetsize == 0 || cpusetsize > 128)
            return -22;
        if (pid != 0 && (uint64_t)pid != cur->pid)
            return -38;

        uint32_t cpu_count = sched_cpu_count();
        int32_t selected = -1;
        for (uint32_t i = 0; i < cpu_count && i < cpusetsize * 8; i++)
        {
            if (mask[i / 8] & (uint8_t)(1U << (i % 8)))
            {
                selected = (int32_t)i;
                break;
            }
        }
        if (selected < 0)
            return -22;
        cur->pinned_cpu = selected;
        return 0;
    }

    case SYSCALL_GETUID:
    case SYSCALL_GETGID:
    case SYSCALL_GETEUID:
    case SYSCALL_GETEGID:
    {
        cred_t *c = perm_cred();
        if (!c)
            return 0;
        return num == SYSCALL_GETUID ? c->uid : num == SYSCALL_GETGID ? c->gid : num == SYSCALL_GETEUID ? c->euid : c->egid;
    }

    case SYSCALL_SETRESUID:
        return (uint64_t)(int64_t)perm_setresuid((uint32_t)arg1, (uint32_t)arg2, (uint32_t)arg3);

    case SYSCALL_SETRESGID:
        return (uint64_t)(int64_t)perm_setresgid((uint32_t)arg1, (uint32_t)arg2, (uint32_t)arg3);

    case SYSCALL_GETRESUID:
    case SYSCALL_GETRESGID:
    {
        cred_t *c = perm_cred();
        uint32_t *r = (uint32_t *)arg1, *e = (uint32_t *)arg2, *sv = (uint32_t *)arg3;
        task_t *t = sched_current_task();
        if (!c || !user_range_mapped(t, arg1, 4) || !user_range_mapped(t, arg2, 4) || !user_range_mapped(t, arg3, 4))
            return (uint64_t)-22;
        int user = num == SYSCALL_GETRESUID;
        *r = user ? c->uid : c->gid;
        *e = user ? c->euid : c->egid;
        *sv = user ? c->suid : c->sgid;
        return 0;
    }

    case SYSCALL_SETGROUPS:
        if (arg1 && (arg1 > CRED_GROUPS || !user_range_mapped(sched_current_task(), arg2, arg1 * 4)))
            return (uint64_t)-22;
        return (uint64_t)(int64_t)perm_setgroups((size_t)arg1, (const uint32_t *)arg2);

    case SYSCALL_GETGROUPS:
        if (arg1 && !user_range_mapped(sched_current_task(), arg2, (arg1 > CRED_GROUPS ? CRED_GROUPS : arg1) * 4))
            return (uint64_t)-22;
        return (uint64_t)(int64_t)perm_getgroups((size_t)arg1, (uint32_t *)arg2);

    case SYSCALL_ACCESS:
        return arg1 ? (uint64_t)(int64_t)perm_real_access((const char *)arg1, (int)arg2) : (uint64_t)-22;

    case SYSCALL_READLINK:
    {
        const char *path = (const char *)arg1;
        char *buf = (char *)arg2;
        size_t size = (size_t)arg3;
        if (!path || !buf)
            return -22;
        {
            int pr = perm_access(path, 0, 0);
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        int n = vfs_readlink(path, buf, size);
        if (n >= 0)
            return n;
        return vfs_stat(path) == 0 ? -22 : -2;
    }

    case SYSCALL_LSTAT:
    {
        const char *path = (const char *)arg1;
        stat_t *st = (stat_t *)arg2;
        if (!path || !st)
            return -22;
        {
            int pr = perm_access(path, 0, 0);
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        vfs_attr_t la;
        int ld = vfs_getattr(path, 0, &la);
        if (ld > 0)
        {
            stat_from_attr(st, &la, ld);
            return 0;
        }
        if (ld == -2 && !unix_sock_path_exists(path) && vfs_stat(path) != 0)
            return -2;
        char probe[256];
        int n = vfs_readlink(path, probe, sizeof(probe));
        if (n >= 0)
        {
            memset(st, 0, sizeof(*st));
            st->st_mode = 0120777;
            st->st_nlink = 1;
            st->st_size = n;
            st->st_blksize = 512;
            return 0;
        }
    }
    __attribute__((fallthrough));
    case SYSCALL_STAT:
    {
        const char *path = (const char *)arg1;
        stat_t *st = (stat_t *)arg2;
        if (!path || !st)
            return -22;
        {
            int pr = perm_access(path, 0, 1);
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        if (unix_sock_path_exists(path))
        {
            memset(st, 0, sizeof(*st));
            st->st_mode = 0140666;
            st->st_nlink = 1;
            st->st_blksize = 512;
            return 0;
        }
        vfs_attr_t at;
        int dv = vfs_getattr(path, 1, &at);
        if (dv > 0)
        {
            stat_from_attr(st, &at, dv);
            return 0;
        }
        fd_entry_t tmp;
        memset(&tmp, 0, sizeof(tmp));
        int is_dir = 0;
        if (vfs_open_entry(path, 0, &tmp) < 0)
        {
            if (vfs_opendir_entry(path, &tmp) < 0)
                return -2;
            is_dir = 1;
        }
        int is_dev = !is_dir && tmp.type == FD_DEV;
        uint32_t sz = (is_dir || is_dev) ? 0 : vfs_size_entry(&tmp);
        int64_t mt = (is_dir || is_dev) ? 0 : vfs_mtime_entry(&tmp);
        uint32_t st_ino_v = 0;
        uint32_t st_dev_v = 0;
        if (is_dir && tmp.dir)
        {
            st_ino_v = tmp.dir->ino;
            st_dev_v = tmp.dir->devid;
        }
        else if (is_dev)
            st_ino_v = (uint32_t)(uintptr_t)tmp.dev_ops;
        else if (tmp.type == FD_FILE && tmp.file)
        {
            st_ino_v = tmp.file->ino;
            st_dev_v = tmp.file->devid;
        }
        if (is_dir)
            vfs_closedir_entry(&tmp);
        else
            vfs_close_entry(&tmp);

        memset(st, 0, sizeof(*st));
        st->st_mode = is_dev ? 0020666 : (is_dir ? 0040755 : 0100755);
        st->st_ino = st_ino_v;
        st->st_dev = st_dev_v;
        st->st_nlink = 1;
        st->st_size = sz;
        st->st_blksize = 512;
        st->st_blocks = (sz + 511) / 512;
        st->st_atime = mt;
        st->st_mtime = mt;
        st->st_ctime = mt;
        return 0;
    }

    case SYSCALL_FSTAT:
    {
        int fd = (int)arg1;
        stat_t *st = (stat_t *)arg2;
        if (!st)
            return -22;
        memset(st, 0, sizeof(*st));
        if (fd == 0 || fd == 1 || fd == 2)
        {
            st->st_mode = 0020666;
            st->st_nlink = 1;
            st->st_blksize = 512;
            return 0;
        }
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -9;
        if (fd < 3 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used)
            return -9;
        if (e->type == FD_FILE && e->file && e->file->fops)
        {
            vfs_attr_t at;
            e->file->fops->getattr(e->file, &at);
            stat_from_attr(st, &at, e->file->devid);
            return 0;
        }
        if (e->type == FD_DEV)
        {
            st->st_mode = 0020666;
            st->st_ino = (uint32_t)(uintptr_t)e->dev_ops;
            st->st_nlink = 1;
            st->st_blksize = 512;
            return 0;
        }
        if (e->type == FD_PTY_MASTER || e->type == FD_PTY_SLAVE ||
            e->type == FD_PIPE_READ || e->type == FD_PIPE_WRITE ||
            e->type == FD_DEV || e->type == FD_STDIO)
        {
            st->st_mode = 0020666;
            st->st_nlink = 1;
            st->st_blksize = 512;
            return 0;
        }
        if (e->type == FD_UNIX_SOCK)
        {
            st->st_mode = 0140666;
            st->st_nlink = 1;
            st->st_blksize = 512;
            return 0;
        }
        if (e->type == FD_DIR)
        {
            st->st_mode = 0040755;
            if (e->dir)
            {
                st->st_ino = e->dir->ino;
                st->st_dev = e->dir->devid;
            }
            st->st_nlink = 1;
            st->st_blksize = 512;
            return 0;
        }
        if (e->type == FD_SHM)
        {
            uint32_t shm_sz = vfs_size_entry(e);
            st->st_mode = 0100600;
            st->st_ino = (uint32_t)(uintptr_t)e->shm;
            st->st_nlink = 1;
            st->st_size = shm_sz;
            st->st_blksize = PAGE_SIZE;
            st->st_blocks = (shm_sz + 511) / 512;
            return 0;
        }
        if (e->type != FD_FILE)
            return -9;
        uint32_t sz = vfs_size_entry(e);
        int64_t mt = vfs_mtime_entry(e);
        st->st_mode = 0100755;
        if (e->file)
        {
            st->st_ino = e->file->ino;
            st->st_dev = e->file->devid;
        }
        st->st_nlink = 1;
        st->st_size = sz;
        st->st_blksize = 512;
        st->st_blocks = (sz + 511) / 512;
        st->st_atime = mt;
        st->st_mtime = mt;
        st->st_ctime = mt;
        return 0;
    }

    case SYSCALL_CHDIR:
    {
        const char *path = (const char *)arg1;
        if (!path)
            return -22;
        {
            int pr = perm_access(path, PERM_X, 1);
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        if (vfs_chdir(path) == 0)
            return 0;
        return vfs_stat(path) < 0 ? -2 : -20;
    }

    case SYSCALL_GETCWD:
    {
        char *buffer = (char *)arg1;
        size_t size = (size_t)arg2;
        if (!buffer || size == 0)
            return -22;
        vfs_getcwd(buffer, size);
        return 0;
    }

    case SYSCALL_MKDIR:
    {
        const char *path = (const char *)arg1;
        if (!path)
            return -22;
        {
            int pr = vfs_stat(path) == 0 ? 0 : perm_create(path, 0);
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        if (vfs_mkdir(path) == 0)
            return 0;
        return vfs_stat(path) == 0 ? -17 : -2;
    }

    case SYSCALL_RMDIR:
    {
        const char *path = (const char *)arg1;
        if (!path)
            return -22;
        {
            int pr = perm_remove(path);
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        if (vfs_rmdir(path) == 0)
            return 0;
        if (vfs_stat(path) < 0)
            return -2;
        fd_entry_t tmp;
        memset(&tmp, 0, sizeof(tmp));
        if (vfs_open_entry(path, 0, &tmp) == 0)
        {
            vfs_close_entry(&tmp);
            return -20;
        }
        return -39;
    }

    case SYSCALL_BRK:
    {
        uint64_t new_brk = arg1;
        task_t *current = sched_current_task();
        if (!current || !current->pml4)
            return -1;

        if (new_brk < USER_HEAP_START)
            return -1;

        uint64_t old_brk = task_vm_owner(current)->heap_brk;

        if (new_brk > task_vm_owner(current)->heap_brk)
        {
            uint64_t start = (task_vm_owner(current)->heap_brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
            uint64_t end = (new_brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
            uint64_t rollback_end = start;

            for (uint64_t virt = start; virt < end; virt += PAGE_SIZE)
            {
                uint64_t phys = alloc_page();
                if (!phys)
                {
                    user_unmap_range(current, start, (size_t)((rollback_end - start) / PAGE_SIZE));
                    return -1;
                }
                memset((void *)(phys + KERNEL_VIRT_OFFSET), 0, PAGE_SIZE);
                if (map_user_page_checked(current->pml4, virt, phys, PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER) < 0)
                {
                    free_page(phys);
                    user_unmap_range(current, start, (size_t)((rollback_end - start) / PAGE_SIZE));
                    return -1;
                }
                rollback_end = virt + PAGE_SIZE;
            }
        }
        else if (new_brk < task_vm_owner(current)->heap_brk)
        {
            uint64_t start = (new_brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
            uint64_t end = (task_vm_owner(current)->heap_brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
            if (end > start)
                user_unmap_range(current, start, (size_t)((end - start) / PAGE_SIZE));
        }

        task_vm_owner(current)->heap_brk = new_brk;
        return old_brk;
    }

    case SYSCALL_SBRK:
    {
        int64_t increment = (int64_t)arg1;
        task_t *current = sched_current_task();
        if (!current || !current->pml4)
            return -1;

        uint64_t old_brk = task_vm_owner(current)->heap_brk;
        uint64_t new_brk = task_vm_owner(current)->heap_brk + increment;

        if (new_brk < USER_HEAP_START)
            return -1;

        if (increment > 0)
        {
            uint64_t start = (task_vm_owner(current)->heap_brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
            uint64_t end = (new_brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
            uint64_t rollback_end = start;

            for (uint64_t virt = start; virt < end; virt += PAGE_SIZE)
            {
                uint64_t phys = alloc_page();
                if (!phys)
                {
                    user_unmap_range(current, start, (size_t)((rollback_end - start) / PAGE_SIZE));
                    return -1;
                }
                memset((void *)(phys + KERNEL_VIRT_OFFSET), 0, PAGE_SIZE);
                if (map_user_page_checked(current->pml4, virt, phys, PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER) < 0)
                {
                    free_page(phys);
                    user_unmap_range(current, start, (size_t)((rollback_end - start) / PAGE_SIZE));
                    return -1;
                }
                rollback_end = virt + PAGE_SIZE;
            }
        }
        else if (increment < 0)
        {
            uint64_t start = (new_brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
            uint64_t end = (task_vm_owner(current)->heap_brk + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
            if (end > start)
                user_unmap_range(current, start, (size_t)((end - start) / PAGE_SIZE));
        }

        task_vm_owner(current)->heap_brk = new_brk;
        return old_brk;
    }

    case SYSCALL_MMAP:
    {
        void *addr = (void *)arg1;
        size_t length = (size_t)arg2;
        int prot = (int)arg3;
        int flags = (int)arg4;

        task_t *current = sched_current_task();
        if (!current || !current->pml4 || length == 0)
            return -1;

        size_t pages = (length + PAGE_SIZE - 1) / PAGE_SIZE;
        uint64_t virt_start = 0;
        uint64_t page_flags = user_pte_flags_from_prot(prot);

        if (flags & 0x10)
        {
            if (!addr || ((uint64_t)addr & (PAGE_SIZE - 1)))
                return -1;
            virt_start = (uint64_t)addr;
            if (virt_start < USER_MMAP_START || virt_start + (uint64_t)pages * PAGE_SIZE > USER_MMAP_END)
                return -1;
            user_unmap_range(current, virt_start, pages);
        }
        else
        {
            virt_start = user_find_mmap_range(current, (uint64_t)addr, pages);
            if (!virt_start)
                return -1;
        }

        size_t mapped_pages = 0;
        for (size_t i = 0; i < pages; i++)
        {
            uint64_t virt = virt_start + (i * PAGE_SIZE);
            if (vm_set_lazy(current->pml4, virt, page_flags) < 0)
            {
                user_unmap_range(current, virt_start, mapped_pages);
                return -12;
            }
            mapped_pages++;
        }

        if (!(flags & 0x10))
            task_vm_owner(current)->mmap_base = virt_start + (uint64_t)pages * PAGE_SIZE;
        return virt_start;
    }

    case SYSCALL_MMAP_FD:
    {
        zen_mmap_fd_args_t *args = (zen_mmap_fd_args_t *)arg1;
        task_t *current = sched_current_task();
        if (!args || !current || !current->pml4 || !current->fd_table)
            return -22;
        if (args->fd < 0 || args->fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *fe = &current->fd_table->entries[args->fd];
        if (!fe->used)
            return -9;
        if (fe->type != FD_SHM)
            return -19;
        if (args->length == 0 || (args->offset & (PAGE_SIZE - 1)))
            return -22;

        int shared = (args->flags & 0x01) != 0;
        size_t pages = (args->length + PAGE_SIZE - 1) / PAGE_SIZE;
        uint64_t first = args->offset / PAGE_SIZE;
        uint64_t page_flags = user_page_flags_from_prot(args->prot);
        if (shared)
            page_flags |= PAGE_SHARED;

        uint64_t virt_start = 0;
        if (args->flags & 0x10)
        {
            virt_start = args->addr;
            if ((virt_start & (PAGE_SIZE - 1)) || virt_start < USER_MMAP_START ||
                virt_start + (uint64_t)pages * PAGE_SIZE > USER_MMAP_END)
                return -22;
            user_unmap_range(current, virt_start, pages);
        }
        else
        {
            virt_start = user_find_mmap_range(current, args->addr, pages);
            if (!virt_start)
                return -12;
        }

        size_t mapped_pages = 0;
        for (size_t i = 0; i < pages; i++)
        {
            uint64_t src = shm_obj_page(fe->shm, first + i);
            if (!src)
            {
                user_unmap_range(current, virt_start, mapped_pages);
                return -22;
            }

            uint64_t phys = src;
            if (shared)
                page_ref(src);
            else
            {
                phys = alloc_page();
                if (!phys)
                {
                    user_unmap_range(current, virt_start, mapped_pages);
                    return -12;
                }
                memcpy((void *)(phys + KERNEL_VIRT_OFFSET), (void *)(src + KERNEL_VIRT_OFFSET), PAGE_SIZE);
            }

            if (map_user_page_checked(current->pml4, virt_start + i * PAGE_SIZE, phys, page_flags) < 0)
            {
                free_page(phys);
                user_unmap_range(current, virt_start, mapped_pages);
                return -12;
            }
            mapped_pages++;
        }

        if (!(args->flags & 0x10))
            task_vm_owner(current)->mmap_base = virt_start + (uint64_t)pages * PAGE_SIZE;
        return virt_start;
    }

    case SYSCALL_MUNMAP:
    {
        void *addr = (void *)arg1;
        size_t length = (size_t)arg2;

        task_t *current = sched_current_task();
        if (!current || !current->pml4)
            return -1;

        if (((uint64_t)addr & (PAGE_SIZE - 1)) || length == 0)
            return -1;

        uint64_t virt_start = (uint64_t)addr;
        size_t pages = (length + PAGE_SIZE - 1) / PAGE_SIZE;
        if (virt_start < USER_MMAP_START || virt_start >= USER_MMAP_END ||
            (uint64_t)pages > (USER_MMAP_END - virt_start) / PAGE_SIZE)
            return -22;
        user_unmap_range(current, virt_start, pages);
        return 0;
    }

    case SYSCALL_MPROTECT:
    {
        void *addr = (void *)arg1;
        size_t length = (size_t)arg2;
        int prot = (int)arg3;

        task_t *current = sched_current_task();
        if (!current || !current->pml4 || ((uint64_t)addr & (PAGE_SIZE - 1)) || length == 0)
            return -1;

        if (prot & ~7)
            return -22;

        size_t pages = (length + PAGE_SIZE - 1) / PAGE_SIZE;
        if (vm_protect_range(current->pml4, (uint64_t)addr, pages, prot) < 0)
            return -12;

        return 0;
    }

    case SYSCALL_MADVISE:
    {
        uint64_t addr = arg1;
        size_t length = (size_t)arg2;
        int advice = (int)arg3;

        task_t *current = sched_current_task();
        if (!current || !current->pml4 || (addr & (PAGE_SIZE - 1)))
            return -22;
        if (length == 0)
            return 0;

        size_t pages = (length + PAGE_SIZE - 1) / PAGE_SIZE;
        if (addr < USER_MMAP_START || addr >= USER_MMAP_END ||
            (uint64_t)pages > (USER_MMAP_END - addr) / PAGE_SIZE)
            return -12;

        if (advice == 4 || advice == 8 || advice == 9)
        {
            vm_discard_range(current->pml4, addr, pages);
            return 0;
        }
        if ((advice >= 0 && advice <= 3) || (advice >= 10 && advice <= 21))
            return 0;
        return -22;
    }

    case SYSCALL_MREMAP:
    {
        task_t *current = sched_current_task();
        uint64_t old_addr = arg1;
        size_t old_size = (size_t)arg2;
        size_t new_size = (size_t)arg3;
        int mflags = (int)arg4;
        uint64_t new_addr = arg5;

        if (!current || !current->pml4 || (old_addr & (PAGE_SIZE - 1)) || !old_size || !new_size || (mflags & ~3))
            return -22;
        if ((mflags & 2) && !(mflags & 1))
            return -22;

        size_t old_pages = (old_size + PAGE_SIZE - 1) / PAGE_SIZE;
        size_t new_pages = (new_size + PAGE_SIZE - 1) / PAGE_SIZE;
        if (old_addr < USER_MMAP_START || old_addr >= USER_MMAP_END ||
            (uint64_t)old_pages > (USER_MMAP_END - old_addr) / PAGE_SIZE)
            return -22;
        if (!vm_range_all_mapped(current->pml4, old_addr, old_pages))
            return -14;

        uint64_t last_pte = vm_get_pte(current->pml4, old_addr + (uint64_t)(old_pages - 1) * PAGE_SIZE);
        uint64_t fill = last_pte & (PAGE_USER | PAGE_WRITABLE | PAGE_PROTNONE);
        if (last_pte & PAGE_COW)
            fill |= PAGE_WRITABLE;

        uint64_t dest = 0;
        if (mflags & 2)
        {
            if ((new_addr & (PAGE_SIZE - 1)) || new_addr < USER_MMAP_START ||
                new_addr >= USER_MMAP_END || (uint64_t)new_pages > (USER_MMAP_END - new_addr) / PAGE_SIZE)
                return -22;
            if (new_addr < old_addr + (uint64_t)old_pages * PAGE_SIZE &&
                old_addr < new_addr + (uint64_t)new_pages * PAGE_SIZE)
                return -22;
            vm_unmap_range(current->pml4, new_addr, new_pages);
            dest = new_addr;
        }
        else
        {
            if (new_pages == old_pages)
                return old_addr;
            if (new_pages < old_pages)
            {
                vm_unmap_range(current->pml4, old_addr + (uint64_t)new_pages * PAGE_SIZE, old_pages - new_pages);
                return old_addr;
            }

            size_t extra = new_pages - old_pages;
            uint64_t tail = old_addr + (uint64_t)old_pages * PAGE_SIZE;
            if (tail + (uint64_t)extra * PAGE_SIZE <= USER_MMAP_END &&
                vm_range_last_used(current->pml4, tail, extra) < 0)
            {
                for (size_t i = 0; i < extra; i++)
                {
                    if (vm_set_lazy(current->pml4, tail + (uint64_t)i * PAGE_SIZE, fill) < 0)
                    {
                        vm_unmap_range(current->pml4, tail, i);
                        return -12;
                    }
                }
                return old_addr;
            }

            if (!(mflags & 1))
                return -12;
            dest = user_find_mmap_range(current, 0, new_pages);
            if (!dest)
                return -12;
        }

        size_t keep = old_pages < new_pages ? old_pages : new_pages;
        int moved_present = 0;
        for (size_t i = 0; i < keep; i++)
        {
            int r = vm_move_page(current->pml4, old_addr + (uint64_t)i * PAGE_SIZE, dest + (uint64_t)i * PAGE_SIZE);
            if (r < 0)
                return -12;
            if (r > 0)
                moved_present = 1;
        }
        for (size_t i = keep; i < new_pages; i++)
        {
            if (vm_set_lazy(current->pml4, dest + (uint64_t)i * PAGE_SIZE, fill) < 0)
                return -12;
        }
        if (old_pages > keep)
            vm_unmap_range(current->pml4, old_addr + (uint64_t)keep * PAGE_SIZE, old_pages - keep);
        if (moved_present)
            tlb_shootdown();
        if (!(mflags & 2))
            task_vm_owner(current)->mmap_base = dest + (uint64_t)new_pages * PAGE_SIZE;
        return dest;
    }

    case SYSCALL_GETTIMEOFDAY:
    {
        timeval_t *tv = (timeval_t *)arg1;
        int32_t *tz = (int32_t *)arg2;
        if (tv)
        {
            uint64_t sec;
            uint32_t nsec;
            rtc_wall_now(&sec, &nsec);
            tv->tv_sec = (int64_t)sec;
            tv->tv_usec = (int64_t)(nsec / 1000U);
        }
        if (tz)
        {
            tz[0] = 0;
            tz[1] = 0;
        }
        return 0;
    }

    case SYSCALL_CLOCK_GETTIME:
    {
        int clk_id = (int)arg1;
        timespec_t *tp = (timespec_t *)arg2;
        if (!tp)
            return -14;
        if (clk_id < 0 || clk_id > 11)
            return -22;

        if (clk_id == 0 || clk_id == 5 || clk_id == 11)
        {
            uint64_t sec;
            uint32_t nsec;
            rtc_wall_now(&sec, &nsec);
            tp->tv_sec = (int64_t)sec;
            tp->tv_nsec = (int64_t)nsec;
        }
        else
        {
            uint64_t ns = hpet_monotonic_ns();
            tp->tv_sec = ns / 1000000000ULL;
            tp->tv_nsec = ns % 1000000000ULL;
        }
        return 0;
    }

    case SYSCALL_NANOSLEEP:
    {
        const timespec_t *req = (const timespec_t *)arg1;
        if (!req)
            return -1;

        uint64_t ms64 = (uint64_t)req->tv_sec * 1000ULL + (uint64_t)req->tv_nsec / 1000000ULL;
        if (ms64 == 0 && (req->tv_sec > 0 || req->tv_nsec > 0))
            ms64 = 1;
        if (ms64 > 0xFFFFFFFFULL)
            ms64 = 0xFFFFFFFFULL;
        sched_sleep_ms((uint32_t)ms64);
        return 0;
    }

    case SYSCALL_SLEEP:
    {
        uint32_t ms = (uint32_t)arg1;
        sched_sleep_ms(ms);
        return 0;
    }

    case SYSCALL_SOCKET_CREATE:
    {
        const char *name = (const char *)arg1;
        if (!name)
            return -1;
        return socket_create(name);
    }

    case SYSCALL_SOCKET_OPEN:
    {
        const char *name = (const char *)arg1;
        socket_file_t **file = (socket_file_t **)arg2;
        if (!name || !file)
            return -1;
        return socket_open(name, file);
    }

    case SYSCALL_SOCKET_READ:
    {
        socket_file_t *file = (socket_file_t *)arg1;
        void *buffer = (void *)arg2;
        uint32_t size = (uint32_t)arg3;
        uint32_t *bytes_read = (uint32_t *)arg4;
        if (!file || !buffer)
            return -1;
        return socket_read(file, buffer, size, bytes_read);
    }

    case SYSCALL_SOCKET_WRITE:
    {
        socket_file_t *file = (socket_file_t *)arg1;
        const void *buffer = (const void *)arg2;
        uint32_t size = (uint32_t)arg3;
        if (!file || !buffer)
            return -1;
        return socket_write(file, buffer, size);
    }

    case SYSCALL_SOCKET_CLOSE:
    {
        socket_file_t *file = (socket_file_t *)arg1;
        if (!file)
            return -1;
        return socket_close(file);
    }

    case SYSCALL_SOCKET_DELETE:
    {
        const char *name = (const char *)arg1;
        if (!name)
            return -1;
        return socket_delete(name);
    }

    case SYSCALL_SOCKET_EXISTS:
    {
        const char *name = (const char *)arg1;
        if (!name)
            return -1;
        return socket_exists(name) ? 1 : 0;
    }

    case SYSCALL_SOCKET_AVAILABLE:
    {
        socket_file_t *file = (socket_file_t *)arg1;
        if (!file)
            return -1;
        return socket_available(file);
    }

    case SYSCALL_UNAME:
    {
        utsname_t *buf = (utsname_t *)arg1;
        if (!buf)
            return -1;

        const char *sysname = "ZenOS";
        const char *machine = "x86_64";
        const char *nodename = "Zen";

        int i = 0;
        while (sysname[i] && i < 64)
        {
            buf->sysname[i] = sysname[i];
            i++;
        }
        buf->sysname[i] = '\0';

        i = 0;
        while (nodename[i] && i < 64)
        {
            buf->nodename[i] = nodename[i];
            i++;
        }
        buf->nodename[i] = '\0';

        i = 0;
        int space_pos = -1;
        while (os_version[i] && i < 64)
        {
            if (os_version[i] == ' ')
            {
                space_pos = i;
                break;
            }
            buf->release[i] = os_version[i];
            i++;
        }
        buf->release[i] = '\0';

        if (space_pos >= 0)
        {
            i = 0;
            int j = space_pos + 1;
            while (os_version[j] && i < 64)
            {
                buf->version[i] = os_version[j];
                i++;
                j++;
            }
            buf->version[i] = '\0';
        }
        else
        {
            buf->version[0] = '\0';
        }

        i = 0;
        while (machine[i] && i < 64)
        {
            buf->machine[i] = machine[i];
            i++;
        }
        buf->machine[i] = '\0';

        return 0;
    }

    case SYSCALL_LOG:
    {
        const char *msg = (const char *)arg1;
        uint32_t level = (uint32_t)arg2;
        uint32_t visibility = (uint32_t)arg3;
        if (!msg || level > 4)
            return -1;
        log("%s", level, visibility, msg);
        return 0;
    }

    case SYSCALL_POWER:
        return (uint64_t)(int64_t)power_request((int)arg1);

    case SYSCALL_SHUTDOWN:
    {
        if (!perm_can_power())
            return (uint64_t)-1;
        shutdown();
        for (;;)
        {
            __asm__ __volatile__("sti; hlt; cli");
        }
    }

    case SYSCALL_REBOOT:
    {
        if (!perm_can_power())
            return (uint64_t)-1;
        reboot();
        for (;;)
        {
            __asm__ __volatile__("cli; hlt");
        }
    }

    case SYSCALL_GET_FRAMEBUFFER:
    {
        fb_info_t *info = (fb_info_t *)arg1;
        if (!info)
            return -1;

        task_t *current = sched_current_task();
        if (!current || !current->pml4)
            return -1;
        uint64_t fb_phys = virt_to_phys(get_kernel_pml4(), (uint64_t)framebuffer_addr);
        if (!fb_phys)
            return -1;

        uint64_t fb_size = framebuffer_pitch * framebuffer_height;
        size_t pages = (fb_size + PAGE_SIZE - 1) / PAGE_SIZE;

        uint64_t user_fb_vaddr = 0x0000600000000000ULL;

        for (size_t i = 0; i < pages; i++)
        {
            uint64_t virt = user_fb_vaddr + i * PAGE_SIZE;
            uint64_t phys = fb_phys + i * PAGE_SIZE;
            map_page(current->pml4, virt, phys, PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER);
        }

        info->addr = user_fb_vaddr;
        info->width = framebuffer_width;
        info->height = framebuffer_height;
        info->bpp = framebuffer_bpp;
        info->pitch = framebuffer_pitch;

        return 0;
    }

    case SYSCALL_UTIME:
    {
        const char *path = (const char *)arg1;
        if (!path)
            return -22;
        {
            int pr = perm_access(path, PERM_W, 1) ? perm_owner(path, 1) : 0;
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        if (vfs_stat(path) < 0)
            return -2;
        uint64_t mtime = arg2;
        if (arg2 == (uint64_t)-1)
        {
            uint32_t ns;
            rtc_wall_now(&mtime, &ns);
        }
        return vfs_utime(path, mtime) < 0 ? -5 : 0;
    }

    case SYSCALL_FDFLAGS:
    {
        int fd = (int)arg1;
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -9;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *fe = &cur->fd_table->entries[fd];
        if (arg2 == 2 || arg2 == 3)
        {
            if (!fe->used)
                return fd < 3 ? (arg2 == 2 ? 2 : 0) : -9;
            if (fe->type == FD_FILE && fe->file)
            {
                if (arg2 == 2)
                    return fe->file->flags;
                fe->file->flags = (fe->file->flags & ~(02000 | 04000)) | ((int)arg3 & (02000 | 04000));
                return 0;
            }
            int nb = fe->nonblock || (fe->type == FD_UNIX_SOCK && fe->usock && fe->usock->nonblock);
            if (arg2 == 3)
            {
                fe->nonblock = ((int)arg3 & 04000) != 0;
                if (fe->type == FD_UNIX_SOCK && fe->usock)
                    unix_sock_set_nonblock(fe->usock, fe->nonblock);
                return 0;
            }
            return (fe->type == FD_PIPE_READ ? 0 : (fe->type == FD_PIPE_WRITE ? 1 : 2)) | (nb ? 04000 : 0);
        }
        if (arg2 == 0)
        {
            if (fe->used)
                return fe->cloexec ? 1 : 0;
            return fd < 3 ? 0 : -9;
        }
        if (!fe->used)
        {
            if (fd >= 3)
                return -9;
            if (!arg3)
                return 0;
            memset(fe, 0, sizeof(*fe));
            fe->type = FD_STDIO;
            fe->used = 1;
            fe->stdio_fd = fd;
        }
        fe->cloexec = arg3 ? 1 : 0;
        return 0;
    }

    case SYSCALL_FB_CLAIM:
    {
        task_t *current = sched_current_task();
        if (!current || !perm_can_power())
            return -1;
        ft_claim(current->pid);
        while (get_key())
            ;
        return 0;
    }

    case SYSCALL_IS_FOCUSED:
    {
        return 1;
    }

    case SYSCALL_KILL:
    {
        int64_t spid = (int64_t)arg1;
        int sig = (int)arg2;
        if (sig < 0 || sig >= NSIG)
            return (uint64_t)(int64_t)-22;
        task_t *kc = sched_current_task();
        int kr;
        if (spid > 0 && perm_signal((uint64_t)spid))
            return (uint64_t)(int64_t)-1;
        if (spid == -1 && !perm_is_root())
            return (uint64_t)(int64_t)-1;
        if ((spid == 0 || spid < -1) && perm_signal(spid ? (uint64_t)(-spid) : (kc ? kc->pgid : 0)))
            return (uint64_t)(int64_t)-1;
        if (spid > 0)
            kr = sched_signal((uint64_t)spid, sig);
        else if (spid == -1)
            kr = sched_signal_all(sig) > 0 ? 0 : -1;
        else
        {
            uint64_t kpgrp = spid == 0 ? (kc ? kc->pgid : 0) : (uint64_t)(-spid);
            kr = sched_signal_pgrp(kpgrp, sig) > 0 ? 0 : -1;
        }
        if (kr == 0)
            return 0;
        return (uint64_t)(int64_t)(kr == -2 ? -1 : -3);
    }

    case SYSCALL_SETPGID:
        return (uint64_t)(int64_t)sched_setpgid(arg1, arg2);

    case SYSCALL_GETPGID:
    {
        uint64_t gpg = 0, gsid = 0;
        int gr = sched_getpgid(arg1, &gpg, &gsid);
        return gr == 0 ? gpg : (uint64_t)(int64_t)gr;
    }

    case SYSCALL_GETSID:
    {
        uint64_t gpg = 0, gsid = 0;
        int gr = sched_getpgid(arg1, &gpg, &gsid);
        return gr == 0 ? gsid : (uint64_t)(int64_t)gr;
    }

    case SYSCALL_SETSID:
        return (uint64_t)sched_setsid();

    case SYSCALL_WAIT_PID:
    {
        int64_t pid = (int64_t)arg1;
        int *wstatus = (int *)arg2;
        int options = (int)arg3;
        return sched_wait_pid(pid, wstatus, options);
    }

    case SYSCALL_LIST_TASKS:
    {
        task_info_t *infos = (task_info_t *)arg1;
        uint32_t max_count = (uint32_t)arg2;
        return sched_list_tasks(infos, max_count);
    }

    case SYSCALL_FORK:
    {
        return (uint64_t)sched_fork(frame_ptr);
    }

    case SYSCALL_PIPE:
    {
        int *pipefd = (int *)arg1;
        if (!pipefd)
            return -1;
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int rfd = fd_alloc(cur->fd_table);
        if (rfd < 0)
            return -1;
        cur->fd_table->entries[rfd].used = 1;
        int wfd = fd_alloc(cur->fd_table);
        if (wfd < 0)
        {
            cur->fd_table->entries[rfd].used = 0;
            return -1;
        }
        pipe_buf_t *pb = (pipe_buf_t *)kmalloc(sizeof(pipe_buf_t));
        if (!pb)
        {
            cur->fd_table->entries[rfd].used = 0;
            cur->fd_table->entries[wfd].used = 0;
            return -1;
        }
        memset(pb, 0, sizeof(pipe_buf_t));
        spinlock_init(&pb->lock);
        pb->readers = 1;
        pb->writers = 1;
        pb->refcount = 2;
        fd_entry_t *re = &cur->fd_table->entries[rfd];
        fd_entry_t *we = &cur->fd_table->entries[wfd];
        memset(re, 0, sizeof(fd_entry_t));
        memset(we, 0, sizeof(fd_entry_t));
        re->type = FD_PIPE_READ;
        re->used = 1;
        re->pipe = pb;
        we->type = FD_PIPE_WRITE;
        we->used = 1;
        we->pipe = pb;
        pipefd[0] = rfd;
        pipefd[1] = wfd;
        return 0;
    }

    case SYSCALL_DUP:
    {
        int oldfd = (int)arg1;
        int minfd = (int)arg2;
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -9;
        if (minfd < 0)
            return -22;
        if (oldfd < 0 || oldfd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *src = &cur->fd_table->entries[oldfd];
        if (!src->used && oldfd >= 3)
            return -9;
        int nfd = fd_alloc_from(cur->fd_table, minfd);
        if (nfd < 0)
            return -24;
        if (!src->used)
        {
            fd_entry_t *dst = &cur->fd_table->entries[nfd];
            memset(dst, 0, sizeof(*dst));
            dst->type = FD_STDIO;
            dst->used = 1;
            dst->stdio_fd = oldfd;
        }
        else if (fd_entry_clone(&cur->fd_table->entries[nfd], src, 0) < 0)
        {
            return -9;
        }
        return nfd;
    }

    case SYSCALL_DUP2:
    {
        int oldfd = (int)arg1;
        int newfd = (int)arg2;
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -9;
        if (oldfd < 0 || oldfd >= TASK_MAX_FDS)
            return -9;
        if (newfd < 0 || newfd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *src = &cur->fd_table->entries[oldfd];
        if (!src->used && oldfd >= 3)
            return -9;
        if (oldfd == newfd)
            return newfd;
        fd_entry_t *dst = &cur->fd_table->entries[newfd];
        if (dst->used)
            fd_close(cur->fd_table, newfd);
        if (!src->used)
        {
            memset(dst, 0, sizeof(*dst));
            dst->type = FD_STDIO;
            dst->used = 1;
            dst->stdio_fd = oldfd;
        }
        else if (fd_entry_clone(dst, src, 0) < 0)
        {
            return -9;
        }
        return newfd;
    }

    case SYSCALL_OPENDIR:
    {
        const char *path = (const char *)arg1;
        if (!path)
            return -22;
        {
            int pr = perm_access(path, PERM_R, 1);
            if (pr)
                return (uint64_t)(int64_t)pr;
        }
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -9;
        if (vfs_stat(path) < 0)
            return -2;
        int fd = fd_alloc(cur->fd_table);
        if (fd < 0)
            return -24;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (vfs_opendir_entry(path, e) < 0)
            return -20;
        return fd;
    }

    case SYSCALL_READDIR:
    {
        int fd = (int)arg1;
        zen_dirent_t *dent = (zen_dirent_t *)arg2;
        if (!dent)
            return -22;
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -9;
        if (fd < 3 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_DIR)
            return -20;
        int is_dir = 0;
        int ret = vfs_readdir_entry(e, dent->d_name, &is_dir);
        if (ret <= 0)
            return ret;
        dent->d_ino = 1;
        dent->d_type = is_dir ? 4 : 8;
        return 1;
    }

    case SYSCALL_CLOSEDIR:
    {
        int fd = (int)arg1;
        if (fd < 3 || fd >= TASK_MAX_FDS)
            return -9;
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_DIR)
            return -20;
        vfs_closedir_entry(e);
        memset(e, 0, sizeof(fd_entry_t));
        return 0;
    }

    case SYSCALL_SIGACTION:
    {
        int sig = (int)arg1;
        zen_sigaction_t *act = (zen_sigaction_t *)arg2;
        zen_sigaction_t *oldact = (zen_sigaction_t *)arg3;
        if (sig <= 0 || sig >= NSIG)
            return -1;
        if (sig == SIGKILL || sig == SIGSTOP)
            return -1;
        task_t *cur = sched_current_task();
        if (!cur)
            return -1;
        if (oldact)
        {
            if (!user_range_mapped(cur, (uint64_t)oldact, sizeof(*oldact)))
                return -14;
            *oldact = cur->sighandlers[sig];
        }
        if (act)
        {
            if (!user_range_mapped(cur, (uint64_t)act, sizeof(*act)))
                return -14;
            zen_sigaction_t na = *act;
            na.mask &= ~((1ull << SIGKILL) | (1ull << SIGSTOP));
            cur->sighandlers[sig] = na;
            if (na.handler == SIG_IGN)
                cur->sig_pending &= ~(1ull << sig);
        }
        return 0;
    }

    case SYSCALL_SIGALTSTACK:
    {
        const zen_stack_t *ss = (const zen_stack_t *)arg1;
        zen_stack_t *oss = (zen_stack_t *)arg2;
        task_t *cur = sched_current_task();
        if (!cur || !frame_ptr)
            return -22;
        if (ss && !user_range_mapped(cur, (uint64_t)ss, sizeof(*ss)))
            return -14;
        if (oss && !user_range_mapped(cur, (uint64_t)oss, sizeof(*oss)))
            return -14;
        int active = on_alt_stack(cur, ((uint64_t *)frame_ptr)[8]);
        zen_stack_t next = {0, 0, 0};
        if (ss)
        {
            next = *ss;
            if (active)
                return -1;
            if (next.flags & ~ZEN_SS_DISABLE)
                return -22;
            if (!(next.flags & ZEN_SS_DISABLE) && next.size < ZEN_MINSIGSTKSZ)
                return -12;
        }
        if (oss)
        {
            oss->sp = cur->sas_sp;
            oss->size = cur->sas_size;
            oss->flags = active ? ZEN_SS_ONSTACK : (cur->sas_size ? 0 : ZEN_SS_DISABLE);
        }
        if (ss)
        {
            int off = next.flags & ZEN_SS_DISABLE;
            cur->sas_sp = off ? 0 : next.sp;
            cur->sas_size = off ? 0 : next.size;
        }
        return 0;
    }

    case SYSCALL_GETRLIMIT:
    {
        int resource = (int)arg1;
        uint64_t *out = (uint64_t *)arg2;
        task_t *cur = sched_current_task();
        if (!cur || resource < 0 || resource > 15)
            return -22;
        if (!user_range_mapped(cur, (uint64_t)out, 2 * sizeof(uint64_t)))
            return -14;
        uint64_t limit = ~0ull;
        if (resource == 3)
            limit = USER_STACK_GROW_MAX;
        else if (resource == 7)
            limit = TASK_MAX_FDS;
        out[0] = limit;
        out[1] = limit;
        return 0;
    }

    case SYSCALL_SIGRETURN:
    {
        task_t *cur = sched_current_task();
        uint64_t *frame = (uint64_t *)frame_ptr;
        if (!cur || !frame)
            return 0;
        uint64_t S = frame[8] - 8;
        if (!user_range_mapped(cur, S, SIGFRAME_SIZE))
        {
            cur->exit_code = SIGSEGV;
            cur->term_sig = SIGSEGV;
            cur->state = TASK_DEAD;
            sched_yield();
            return 0;
        }
        uint64_t *sf = (uint64_t *)S;
        if (sf[7] == ASYNC_SIG_MAGIC)
        {
            if (!user_range_mapped(cur, S, ASYNC_SIGFRAME_SIZE))
            {
                cur->exit_code = SIGSEGV;
                cur->term_sig = SIGSEGV;
                cur->state = TASK_DEAD;
                sched_yield();
                return 0;
            }
            registers_t saved;
            memcpy(&saved, (void *)(S + ASYNC_REGS_OFF), sizeof(saved));
            if (saved.rip < USER_SPACE_START || saved.rip >= USER_SPACE_END ||
                saved.userrsp < USER_SPACE_START || saved.userrsp >= USER_SPACE_END)
            {
                cur->exit_code = SIGSEGV;
                cur->term_sig = SIGSEGV;
                cur->state = TASK_DEAD;
                sched_yield();
                return 0;
            }
            saved.cs = USER_CS_SEL;
            saved.ss = USER_SS_SEL;
            saved.ds = USER_SS_SEL;
            saved.rflags = (saved.rflags & 0xCD5ULL) | 0x202ULL;
            saved.int_no = 0;
            saved.err_code = 0;
            cur->sig_mask = sf[4] & ~((1ull << SIGKILL) | (1ull << SIGSTOP));
            fpu_restore_state((void *)(S + ASYNC_FPU_OFF));
            sig_return_iret(&saved);
        }
        uint64_t saved_rax = sf[1];
        if (sf[2] < USER_SPACE_START || sf[2] >= USER_SPACE_END ||
            sf[5] < USER_SPACE_START || sf[5] >= USER_SPACE_END)
        {
            cur->exit_code = SIGSEGV;
            cur->term_sig = SIGSEGV;
            cur->state = TASK_DEAD;
            sched_yield();
            return 0;
        }
        frame[7] = sf[2];
        frame[6] = (sf[3] & 0xCD5ULL) | 0x202ULL;
        cur->sig_mask = sf[4] & ~((1ull << SIGKILL) | (1ull << SIGSTOP));
        frame[8] = sf[5];
        return saved_rax;
    }

    case SYSCALL_UMASK:
    {
        task_t *cur = sched_current_task();
        if (!cur)
            return -1;
        task_t *owner = task_vm_owner(cur);
        uint32_t prev = owner->umask;
        owner->umask = (uint32_t)arg1 & 0777;
        return prev;
    }

    case SYSCALL_SIGPENDING:
    {
        uint64_t *set = (uint64_t *)arg1;
        task_t *cur = sched_current_task();
        if (!cur)
            return -1;
        if (!set || !user_range_mapped(cur, (uint64_t)set, sizeof(*set)))
            return -14;
        *set = (__atomic_load_n(&cur->sig_pending, __ATOMIC_ACQUIRE) & cur->sig_mask) >> 1;
        return 0;
    }

    case SYSCALL_SIGPROCMASK:
    {
        int how = (int)arg1;
        uint64_t *set = (uint64_t *)arg2;
        uint64_t *oldset = (uint64_t *)arg3;
        task_t *cur = sched_current_task();
        if (!cur)
            return -1;
        if (oldset && !user_range_mapped(cur, (uint64_t)oldset, sizeof(*oldset)))
            return -14;
        if (set && !user_range_mapped(cur, (uint64_t)set, sizeof(*set)))
            return -14;
        uint64_t prev = cur->sig_mask;
        if (set)
        {
            uint64_t v = *set << 1;
            if (how == 0)
                cur->sig_mask |= v;
            else if (how == 1)
                cur->sig_mask &= ~v;
            else if (how == 2)
                cur->sig_mask = v;
            else
                return -22;
            cur->sig_mask &= ~((1ull << SIGKILL) | (1ull << SIGSTOP));
        }
        if (oldset)
            *oldset = prev >> 1;
        return 0;
    }

    case SYSCALL_HALT:
    {
        sched_yield();
        return 0;
    }

    case SYSCALL_SOCKET:
    {
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int domain = (int)arg1;
        int type = (int)arg2;
        int protocol = (int)arg3;
        if (domain != 2 || (type & 0xF) != 1)
            return (uint64_t)(int64_t)-97;
        if (protocol != 0 && protocol != 6)
            return (uint64_t)(int64_t)-93;
        zsock_t *z = zsock_create();
        if (!z)
            return (uint64_t)(int64_t)-105;
        int fd = fd_alloc(cur->fd_table);
        if (fd < 0)
        {
            zsock_release(z);
            return (uint64_t)(int64_t)-24;
        }
        fd_entry_t *e = &cur->fd_table->entries[fd];
        e->used = 1;
        e->type = FD_INET_SOCK;
        e->cloexec = !!(type & 0x80000);
        e->isock = z;
        zsock_set_nonblock(z, !!(type & 0x800));
        return (uint64_t)(int64_t)fd;
    }

    case SYSCALL_CONNECT:
    {
        zsock_t *z = inet_sock_from_fd((int)arg1);
        zen_sockaddr_in_t *addr = (zen_sockaddr_in_t *)arg2;
        uint32_t addrlen = (uint32_t)arg3;
        if (!z)
            return (uint64_t)(int64_t)-88;
        if (!addr || addrlen < sizeof(zen_sockaddr_in_t))
            return (uint64_t)(int64_t)-22;
        if (addr->sin_family != 2)
            return (uint64_t)(int64_t)-97;
        return (uint64_t)(int64_t)zsock_connect(z, addr->sin_addr, ntohs(addr->sin_port));
    }

    case SYSCALL_SEND:
    {
        zsock_t *z = inet_sock_from_fd((int)arg1);
        const void *buf = (const void *)arg2;
        size_t len = (size_t)arg3;
        if (!z)
            return (uint64_t)(int64_t)-88;
        if (!buf)
            return (uint64_t)(int64_t)-22;
        return (uint64_t)(int64_t)zsock_send(z, buf, len);
    }

    case SYSCALL_RECV:
    {
        zsock_t *z = inet_sock_from_fd((int)arg1);
        void *buf = (void *)arg2;
        size_t len = (size_t)arg3;
        if (!z)
            return (uint64_t)(int64_t)-88;
        if (!buf)
            return (uint64_t)(int64_t)-22;
        return (uint64_t)(int64_t)zsock_recv(z, buf, len);
    }

    case SYSCALL_CLOSESOCKET:
    {
        task_t *cur = sched_current_task();
        int fd = (int)arg1;
        if (!cur || !cur->fd_table || fd < 0 || fd >= TASK_MAX_FDS)
            return (uint64_t)(int64_t)-9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_INET_SOCK)
            return (uint64_t)(int64_t)-88;
        return (uint64_t)(int64_t)fd_close(cur->fd_table, fd);
    }

    case SYSCALL_SOCK_SHUTDOWN:
    {
        zsock_t *z = inet_sock_from_fd((int)arg1);
        if (!z)
            return (uint64_t)(int64_t)-88;
        return (uint64_t)(int64_t)zsock_shutdown(z, (int)arg2);
    }

    case SYSCALL_GETSOCKOPT:
    {
        zsock_t *z = inet_sock_from_fd((int)arg1);
        int level = (int)arg2;
        int opt = (int)arg3;
        int *val = (int *)arg4;
        uint32_t *vlen = (uint32_t *)arg5;
        if (!val || !vlen || *vlen < sizeof(int))
            return (uint64_t)(int64_t)-22;
        int out = 0;
        if (!z)
        {
            task_t *cur = sched_current_task();
            int fd = (int)arg1;
            if (!cur || !cur->fd_table || fd < 0 || fd >= TASK_MAX_FDS || !cur->fd_table->entries[fd].used)
                return (uint64_t)(int64_t)-9;
            if (cur->fd_table->entries[fd].type != FD_UNIX_SOCK)
                return (uint64_t)(int64_t)-88;
            unix_sock_t *u = cur->fd_table->entries[fd].usock;
            if (level != 1)
                return (uint64_t)(int64_t)-92;
            if (opt == 3)
                out = u->type == UNIX_SOCK_STREAM ? 1 : u->type == UNIX_SOCK_DGRAM ? 2 : 5;
            else if (opt == 39)
                out = 1;
            else if (opt == 30)
                out = u->acceptconn;
            else if (opt == 7 || opt == 8)
                out = UNIX_BUF_SIZE;
            else if (opt != 4 && opt != 38)
                return (uint64_t)(int64_t)-92;
        }
        else if (level == 1 && opt == 4)
            out = zsock_take_error(z);
        else if (level == 1 && opt == 3)
            out = 1;
        *val = out;
        *vlen = sizeof(int);
        return 0;
    }

    case SYSCALL_SCHED_SETSCHEDULER:
    {
        int policy = (int)arg2 & ~0x40000000;
        const int *prio = (const int *)arg3;
        if (!prio || (int64_t)arg1 < 0)
            return (uint64_t)(int64_t)-22;
        if (policy == 1 || policy == 2)
            return (uint64_t)(int64_t)-1;
        if ((policy != 0 && policy != 3 && policy != 5) || *prio != 0)
            return (uint64_t)(int64_t)-22;
        int r = sched_policy_of(arg1, policy);
        return (uint64_t)(int64_t)(r < 0 ? r : 0);
    }

    case SYSCALL_SCHED_GETSCHEDULER:
        return (uint64_t)(int64_t)sched_policy_of(arg1, -1);

    case SYSCALL_MLOCK:
    {
        task_t *cur = sched_current_task();
        uint64_t start = arg1 & ~(uint64_t)(PAGE_SIZE - 1);
        uint64_t end = arg1 + arg2;
        if (!cur || !cur->pml4 || end < arg1 || end > 0x800000000000ULL)
            return (uint64_t)(int64_t)-22;
        for (uint64_t v = start; v < end; v += PAGE_SIZE)
        {
            uint64_t e = vm_get_pte(cur->pml4, v);
            if (!(e & (PAGE_PRESENT | PAGE_LAZY)) || (e & PAGE_PROTNONE) ||
                !vm_user_phys(cur->pml4, v, !!(e & (PAGE_WRITABLE | PAGE_COW))))
                return (uint64_t)(int64_t)-12;
        }
        return 0;
    }

    case SYSCALL_GETRUSAGE:
    {
        int who = (int)arg1;
        int64_t *out = (int64_t *)arg2;
        task_t *cur = sched_current_task();
        if (who < -1 || who > 1)
            return (uint64_t)(int64_t)-22;
        if (!cur || !user_range_mapped(cur, (uint64_t)out, 4 * sizeof(int64_t)))
            return (uint64_t)(int64_t)-14;
        uint64_t ut = 0, st = 0;
        if (who != -1)
            sched_cpu_usage(who == 1, &ut, &st);
        out[0] = (int64_t)(ut / SCHED_HZ);
        out[1] = (int64_t)(ut % SCHED_HZ * 1000000 / SCHED_HZ);
        out[2] = (int64_t)(st / SCHED_HZ);
        out[3] = (int64_t)(st % SCHED_HZ * 1000000 / SCHED_HZ);
        return 0;
    }

    case SYSCALL_SETPRIORITY:
    case SYSCALL_GETPRIORITY:
    {
        int which = (int)arg1;
        int set = num == SYSCALL_SETPRIORITY;
        int nice = set ? (int)arg3 : 0;
        if (which < 0 || which > 2)
            return (uint64_t)(int64_t)-22;
        nice = nice < -20 ? -20 : nice > 19 ? 19 : nice;
        int r = sched_nice(which, arg2, &nice, set);
        if (r < 0)
            return (uint64_t)(int64_t)r;
        return set ? 0 : (uint64_t)(20 - nice);
    }

    case SYSCALL_POLL:
    {
        pollfd_t *fds = (pollfd_t *)arg1;
        size_t count = (size_t)arg2;
        int timeout = (int)arg3;
        if (!fds && count)
            return -22;
        if (count > 1024)
            return -22;

        int ready = poll_fds_once(fds, count);
        if (ready || timeout == 0)
            return ready;

        uint64_t deadline = 0;
        if (timeout > 0)
            deadline = sched_now_ticks() + ((uint64_t)timeout * SCHED_HZ + 999) / 1000;
        for (;;)
        {
            uint32_t seq = sched_io_seq();
            ready = poll_fds_once(fds, count);
            if (ready)
                return ready;
            if (timeout > 0 && sched_now_ticks() >= deadline)
                return 0;
            if (signal_interrupts(sched_current_task()))
                return (uint64_t)(int64_t)-4;
            sched_wait_io(seq, 10);
        }
    }

    case SYSCALL_SYMLINK:
        {
            if (!arg1 || !arg2)
                return (uint64_t)-22;
            int pr = perm_create((const char *)arg2, 0);
            return (uint64_t)(int64_t)(pr ? pr : vfs_symlink((const char *)arg1, (const char *)arg2));
        }

    case SYSCALL_LINK:
        {
            if (!arg1 || !arg2)
                return (uint64_t)-22;
            int pr = perm_owner((const char *)arg1, 0);
            if (!pr)
                pr = perm_create((const char *)arg2, 0);
            return (uint64_t)(int64_t)(pr ? pr : vfs_link((const char *)arg1, (const char *)arg2));
        }

    case SYSCALL_CHMOD:
        {
            if (!arg1)
                return (uint64_t)-22;
            uint32_t mode = (uint32_t)arg2;
            int pr = perm_chmod((const char *)arg1, &mode);
            return (uint64_t)(int64_t)(pr ? pr : vfs_chmod((const char *)arg1, mode));
        }

    case SYSCALL_CHOWN:
        {
            if (!arg1)
                return (uint64_t)-22;
            int pr = perm_chown((const char *)arg1, (uint32_t)arg2, (uint32_t)arg3);
            if (!pr && !(pr = vfs_chown((const char *)arg1, (uint32_t)arg2, (uint32_t)arg3)))
                perm_chown_done((const char *)arg1);
            return (uint64_t)(int64_t)pr;
        }

    case SYSCALL_SETITIMER:
    {
        if ((int)arg1 != 0)
            return -22;
        const long *in = (const long *)arg2;
        long *out = (long *)arg3;
        uint64_t value = 0, interval = 0;
        if (in)
        {
            if (in[0] < 0 || in[2] < 0 || (uint64_t)in[1] >= 1000000 || (uint64_t)in[3] >= 1000000)
                return -22;
            interval = (uint64_t)in[0] * SCHED_HZ + ((uint64_t)in[1] * SCHED_HZ + 999999) / 1000000;
            value = (uint64_t)in[2] * SCHED_HZ + ((uint64_t)in[3] * SCHED_HZ + 999999) / 1000000;
        }
        uint64_t old_value = 0, old_interval = 0;
        sched_itimer(in != NULL, value, interval, &old_value, &old_interval);
        if (out)
        {
            out[0] = old_interval / SCHED_HZ;
            out[1] = (old_interval % SCHED_HZ) * 1000000 / SCHED_HZ;
            out[2] = old_value / SCHED_HZ;
            out[3] = (old_value % SCHED_HZ) * 1000000 / SCHED_HZ;
        }
        return 0;
    }

    case SYSCALL_SIGSUSPEND:
    {
        task_t *cur = sched_current_task();
        uint64_t *set = (uint64_t *)arg1;
        if (!cur || !user_range_mapped(cur, (uint64_t)set, sizeof(*set)))
            return (uint64_t)(int64_t)-14;
        cur->sig_saved_mask = cur->sig_mask;
        cur->sig_restore_mask = 1;
        cur->sig_mask = (*set << 1) & ~((1ull << SIGKILL) | (1ull << SIGSTOP));
        while (!signal_interrupts(cur))
            sched_wait_io(sched_io_seq(), 10);
        return (uint64_t)(int64_t)-4;
    }

    case SYSCALL_SIGTIMEDWAIT:
    {
        task_t *cur = sched_current_task();
        uint64_t *set = (uint64_t *)arg1;
        const timespec_t *ts = (const timespec_t *)arg2;
        if (!cur || !user_range_mapped(cur, (uint64_t)set, sizeof(*set)) ||
            (ts && !user_range_mapped(cur, (uint64_t)ts, sizeof(*ts))))
            return (uint64_t)(int64_t)-14;
        if (ts && (ts->tv_sec < 0 || ts->tv_nsec < 0 || ts->tv_nsec >= 1000000000))
            return (uint64_t)(int64_t)-22;
        uint64_t wanted = (*set << 1) & ~((1ull << SIGKILL) | (1ull << SIGSTOP));
        uint64_t deadline = 0;
        if (ts)
        {
            uint64_t ns_per_tick = 1000000000ull / SCHED_HZ;
            uint64_t sec = (uint64_t)ts->tv_sec > 0xFFFFFFFFull ? 0xFFFFFFFFull : (uint64_t)ts->tv_sec;
            deadline = sched_now_ticks() + sec * SCHED_HZ +
                       ((uint64_t)ts->tv_nsec + ns_per_tick - 1) / ns_per_tick;
        }
        for (;;)
        {
            uint32_t seq = sched_io_seq();
            uint64_t found = __atomic_load_n(&cur->sig_pending, __ATOMIC_ACQUIRE) & wanted;
            if (found)
            {
                int sig = __builtin_ctzll(found);
                __atomic_fetch_and(&cur->sig_pending, ~(1ull << sig), __ATOMIC_ACQ_REL);
                return sig;
            }
            if (signal_interrupts(cur))
                return (uint64_t)(int64_t)-4;
            if (ts && sched_now_ticks() >= deadline)
                return (uint64_t)(int64_t)-11;
            sched_wait_io(seq, 5);
        }
    }

    case SYSCALL_POWERINFO:
    {
        acpi_power_info_t *pi = (acpi_power_info_t *)arg1;
        task_t *cur = sched_current_task();
        acpi_power_info_t tmp;
        if (!pi || !cur || !user_range_mapped(cur, (uint64_t)pi, sizeof(*pi)))
            return -14;
        AcpiGetPowerInfo(&tmp);
        if (net_is_up())
            tmp.flags |= ACPI_POWER_NET;
        memcpy(pi, &tmp, sizeof(tmp));
        return 0;
    }

    case SYSCALL_PING:
    {
        const uint8_t *ip = (const uint8_t *)arg1;
        uint32_t timeout = (uint32_t)arg2;
        if (!ip)
            return (uint64_t)(int64_t)-22;
        if (timeout > 10000)
            timeout = 10000;
        return (uint64_t)(int64_t)net_ping(ip, timeout);
    }

    case SYSCALL_GETHOSTBYNAME:
    {
        const char *hostname = (const char *)arg1;
        uint8_t *ip_out = (uint8_t *)arg2;
        if (!hostname || !ip_out)
            return -1;
        return (uint64_t)(int64_t)dns_resolve(hostname, ip_out);
    }

    case SYSCALL_FUTEX:
    {
        volatile uint32_t *uaddr = (volatile uint32_t *)(uintptr_t)arg1;
        int op = (int)arg2;
        uint32_t val = (uint32_t)arg3;

        if (op == FUTEX_WAIT)
        {
            int64_t tmo = -1;
            const timespec_t *ts = (const timespec_t *)(uintptr_t)arg4;
            if (ts)
                tmo = ts->tv_sec * 1000 + (ts->tv_nsec + 999999) / 1000000;
            return (uint64_t)(int64_t)sched_futex_wait(uaddr, val, tmo);
        }
        if (op == FUTEX_WAKE)
            return (uint64_t)sched_futex_wake(uaddr, val);
        return (uint64_t)(int64_t)-22;
    }

    case SYSCALL_PTY_OPEN:
    {

        int *slave_fd_out = (int *)(uintptr_t)arg1;
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table || !slave_fd_out)
            return (uint64_t)(int64_t)-1;

        pty_buf_t *pty = (pty_buf_t *)kmalloc(sizeof(pty_buf_t));
        if (!pty)
            return (uint64_t)(int64_t)-1;
        memset(pty, 0, sizeof(pty_buf_t));

        pty->ws_rows = 24;
        pty->ws_cols = 80;
        pty->ws_xpixel = 0;
        pty->ws_ypixel = 0;
        pty->master_open = 1;
        pty->master_refs = 1;
        pty->slave_open = 1;
        pty->slave_refs = 1;
        pty->refcount = 2;
        pty_defaults(pty);

        int mfd = fd_alloc(cur->fd_table);
        if (mfd < 0)
        {
            kfree(pty);
            return (uint64_t)(int64_t)-1;
        }
        cur->fd_table->entries[mfd].used = 1;

        int sfd = fd_alloc(cur->fd_table);
        if (sfd < 0)
        {
            cur->fd_table->entries[mfd].used = 0;
            kfree(pty);
            return (uint64_t)(int64_t)-1;
        }

        fd_entry_t *me = &cur->fd_table->entries[mfd];
        memset(me, 0, sizeof(*me));
        me->used = 1;
        me->type = FD_PTY_MASTER;
        me->pty = pty;

        fd_entry_t *se = &cur->fd_table->entries[sfd];
        memset(se, 0, sizeof(*se));
        se->used = 1;
        se->type = FD_PTY_SLAVE;
        se->pty = pty;

        *slave_fd_out = sfd;
        return (uint64_t)(unsigned int)mfd;
    }

    case SYSCALL_IOCTL:
    {
        int fd = (int)arg1;
        unsigned long req = (unsigned long)arg2;
        void *argp = (void *)(uintptr_t)arg3;

        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return (uint64_t)(int64_t)-1;

        fd_entry_t *e = NULL;
        if (fd >= 0 && fd < TASK_MAX_FDS && cur->fd_table->entries[fd].used)
            e = &cur->fd_table->entries[fd];

        if (!e)
        {
            if (fd == 0 || fd == 1 || fd == 2)
                return (uint64_t)console_ioctl_fallback(req, argp);
            return (uint64_t)(int64_t)-1;
        }

        if (e->type == FD_STDIO)
            return (uint64_t)(int64_t)tty_console_ioctl(req, argp);

        if (req == ZEN_FIONBIO && argp && e->type != FD_DEV && e->type != FD_INET_SOCK)
        {
            int on = *(int *)argp != 0;
            e->nonblock = on;
            if (e->type == FD_UNIX_SOCK && e->usock)
                unix_sock_set_nonblock(e->usock, on);
            return 0;
        }

        if (e->type == FD_PTY_MASTER || e->type == FD_PTY_SLAVE)
        {
            pty_buf_t *pty = e->pty;
            if ((req == ZEN_TCGETS || req == ZEN_TCSETS || req == ZEN_TCSETSW || req == ZEN_TCSETSF) && !argp)
                return (uint64_t)(int64_t)-1;
            if (req == ZEN_TCGETS)
            {
                pty_export_termios(pty, (zen_termios_t *)argp);
                return 0;
            }
            if (req == ZEN_TCSETS || req == ZEN_TCSETSW)
            {
                pty_import_termios(pty, (const zen_termios_t *)argp, 0);
                return 0;
            }
            if (req == ZEN_TCSETSF)
            {
                pty_import_termios(pty, (const zen_termios_t *)argp, 1);
                return 0;
            }
            if (req == ZEN_TIOCGWINSZ && argp)
            {
                zen_winsize_t *ws = (zen_winsize_t *)argp;
                ws->ws_row = pty->ws_rows;
                ws->ws_col = pty->ws_cols;
                ws->ws_xpixel = pty->ws_xpixel;
                ws->ws_ypixel = pty->ws_ypixel;
                return 0;
            }
            if (req == ZEN_TIOCSWINSZ && argp)
            {
                zen_winsize_t *ws = (zen_winsize_t *)argp;
                pty->ws_rows = ws->ws_row;
                pty->ws_cols = ws->ws_col;
                pty->ws_xpixel = ws->ws_xpixel;
                pty->ws_ypixel = ws->ws_ypixel;
                return 0;
            }
            if (req == ZEN_FIONREAD && argp)
            {
                int *out = (int *)argp;
                if (e->type == FD_PTY_MASTER)
                    *out = (int)pty->s2m_count;
                else if (pty->lflag & ZEN_ICANON)
                    *out = (int)pty->m2s_ready;
                else
                    *out = (int)pty->m2s_count;
                return 0;
            }
            if (req == ZEN_TIOCGPGRP)
            {
                if (!argp)
                    return (uint64_t)(int64_t)-14;
                task_t *pc = sched_current_task();
                *(int *)argp = pty->pgrp > 0 ? (int)pty->pgrp : (pc ? (int)pc->pgid : 0);
                return 0;
            }
            if (req == ZEN_TIOCSPGRP)
            {
                if (!argp)
                    return (uint64_t)(int64_t)-14;
                if (*(int *)argp <= 0)
                    return (uint64_t)(int64_t)-22;
                pty->pgrp = *(int *)argp;
                return 0;
            }
            if (req == ZEN_TIOCSCTTY)
            {
                task_t *pc = sched_current_task();
                if (pty->pgrp <= 0 && pc)
                    pty->pgrp = (int32_t)pc->pgid;
                return 0;
            }
            if (req == ZEN_TIOCGSID)
            {
                if (!argp)
                    return (uint64_t)(int64_t)-14;
                task_t *pc = sched_current_task();
                *(int *)argp = pc ? (int)pc->sid : 0;
                return 0;
            }
            if (req == ZEN_TCFLSH)
            {
                int q = (int)(uintptr_t)argp;
                if (q == 0 || q == 2)
                {
                    zen_termios_t cur;
                    pty_export_termios(pty, &cur);
                    pty_import_termios(pty, &cur, 1);
                }
                return 0;
            }
            if (req == ZEN_TIOCSPTYGID || req == ZEN_TIOCNOTTY || req == ZEN_TCSBRK ||
                req == ZEN_TCXONC || req == ZEN_TIOCEXCL || req == ZEN_TIOCNXCL ||
                req == ZEN_FIONBIO)
                return 0;
            if (req == ZEN_TIOCOUTQ || req == ZEN_TIOCGETD)
            {
                if (argp)
                    *(int *)argp = 0;
                return 0;
            }
            return 0;
        }
        if (e->type == FD_DEV)
        {
            struct dev_entry *d = e->dev_ops;
            if (!d || !d->ioctl)
                return (uint64_t)(int64_t)-1;
            return (uint64_t)(int64_t)d->ioctl(req, argp);
        }
        if (e->type == FD_INET_SOCK)
        {
            if (req == ZEN_FIONBIO && argp)
            {
                zsock_set_nonblock(e->isock, *(int *)argp != 0);
                return 0;
            }
            if (req == ZEN_FIONREAD && argp)
            {
                *(int *)argp = zsock_rx_avail(e->isock);
                return 0;
            }
            return (uint64_t)(int64_t)-25;
        }
        if (req == ZEN_FIONREAD || req == ZEN_FIONBIO)
            return 0;
        return (uint64_t)(int64_t)-25;
    }

    case SYSCALL_SHM_CREATE:
    {
        const char *name = (const char *)arg1;
        size_t size = (size_t)arg2;
        shm_info_t *info = (shm_info_t *)arg3;
        if (!name || size == 0 || !info)
            return -1;

        for (int i = 0; i < SHM_MAX; i++)
            if (shm_table[i].in_use && strcmp(shm_table[i].name, name) == 0)
                return -1;

        int slot = -1;
        for (int i = 0; i < SHM_MAX; i++)
            if (!shm_table[i].in_use)
            {
                slot = i;
                break;
            }
        if (slot < 0)
            return -1;

        size_t pages = (size + PAGE_SIZE - 1) / PAGE_SIZE;
        uint64_t phys = alloc_pages(pages);
        if (!phys)
            return -1;
        memset((void *)(phys + KERNEL_VIRT_OFFSET), 0, pages * PAGE_SIZE);

        task_t *current = sched_current_task();
        if (!current || !current->pml4)
        {
            free_pages(phys, pages);
            return -1;
        }

        uint64_t virt = SHM_VIRT_BASE + (uint64_t)slot * 0x10000000ULL;
        for (size_t i = 0; i < pages; i++)
        {
            if (map_user_page_checked(current->pml4, virt + i * PAGE_SIZE, phys + i * PAGE_SIZE,
                                      PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER) < 0)
            {
                user_unmap_range(current, virt, i);
                free_pages(phys, pages);
                return -1;
            }
        }

        strncpy(shm_table[slot].name, name, SHM_NAME_MAX - 1);
        shm_table[slot].name[SHM_NAME_MAX - 1] = '\0';
        shm_table[slot].phys = phys;
        shm_table[slot].pages = pages;
        shm_table[slot].refs = 1;
        shm_table[slot].owner_uid = perm_euid();
        shm_table[slot].in_use = true;

        info->addr = virt;
        info->size = pages * PAGE_SIZE;
        return 0;
    }

    case SYSCALL_SHM_OPEN:
    {
        const char *name = (const char *)arg1;
        shm_info_t *info = (shm_info_t *)arg2;
        if (!name || !info)
            return -1;

        int slot = -1;
        for (int i = 0; i < SHM_MAX; i++)
            if (shm_table[i].in_use && strcmp(shm_table[i].name, name) == 0)
            {
                slot = i;
                break;
            }
        if (slot < 0)
            return -1;

        task_t *current = sched_current_task();
        if (!current || !current->pml4)
            return -1;

        uint64_t virt = SHM_VIRT_BASE + (uint64_t)slot * 0x10000000ULL;
        for (size_t i = 0; i < shm_table[slot].pages; i++)
            map_page(current->pml4, virt + i * PAGE_SIZE,
                     shm_table[slot].phys + i * PAGE_SIZE,
                     PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER);

        shm_table[slot].refs++;
        info->addr = virt;
        info->size = shm_table[slot].pages * PAGE_SIZE;
        return 0;
    }

    case SYSCALL_SHM_CLOSE:
    {
        const char *name = (const char *)arg1;
        if (!name)
            return -1;

        for (int i = 0; i < SHM_MAX; i++)
        {
            if (shm_table[i].in_use && strcmp(shm_table[i].name, name) == 0)
            {
                task_t *current = sched_current_task();
                if (!current || !current->pml4)
                    return -1;

                uint64_t virt = SHM_VIRT_BASE + (uint64_t)i * 0x10000000ULL;
                for (size_t p = 0; p < shm_table[i].pages; p++)
                    unmap_page(current->pml4, virt + p * PAGE_SIZE);

                if (shm_table[i].refs > 0)
                    shm_table[i].refs--;

                if (shm_table[i].refs == 0)
                {
                    free_pages(shm_table[i].phys, shm_table[i].pages);
                    memset(&shm_table[i], 0, sizeof(shm_table[i]));
                }
                return 0;
            }
        }
        return -1;
    }

    case SYSCALL_SET_FOCUS:
    {
        (void)arg1;
        return 0;
    }

    case SYSCALL_ARCH_PRCTL:
    {
        task_t *current = sched_current_task();
        if (!current || current->is_kernel_task)
            return -38;

        switch (arg1)
        {
        case ARCH_SET_FS:
            current->user_fs_base = arg2;
            write_msr64(MSR_FS_BASE, arg2);
            return 0;
        case ARCH_GET_FS:
            return write_user_u64(current, arg2, current->user_fs_base);
        case ARCH_SET_GS:
            current->user_gs_base = arg2;
            write_msr64(MSR_GS_BASE, arg2);
            return 0;
        case ARCH_GET_GS:
            return write_user_u64(current, arg2, current->user_gs_base);
        default:
            return -22;
        }
    }

    case SYSCALL_UNIX_SOCKET:
    {
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int domain = (int)arg1;
        int type = (int)arg2;
        int base_type = type & 0xF;
        int nonblock = !!(type & UNIX_SOCK_NONBLOCK);
        int cloexec = !!(type & UNIX_SOCK_CLOEXEC);
        if (domain != UNIX_AF_LOCAL)
            return -97;
        if (base_type != UNIX_SOCK_STREAM && base_type != UNIX_SOCK_DGRAM && base_type != UNIX_SOCK_SEQPACKET)
            return -93;
        unix_sock_t *s = unix_sock_alloc();
        if (!s)
            return -12;
        int fd = fd_alloc(cur->fd_table);
        if (fd < 0)
        {
            unix_sock_free(s);
            return -24;
        }
        fd_entry_t *e = &cur->fd_table->entries[fd];
        e->used = 1;
        e->type = FD_UNIX_SOCK;
        e->cloexec = cloexec;
        e->usock = s;
        s->domain = domain;
        s->type = base_type;
        unix_sock_set_nonblock(s, nonblock);
        return fd;
    }

    case SYSCALL_UNIX_BIND:
    {
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int fd = (int)arg1;
        const sa_un_t *addr = (const sa_un_t *)arg2;
        char path[UNIX_PATH_MAX];
        if (!addr)
            return -22;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_UNIX_SOCK)
            return -88;
        int r = unix_sock_copy_user_path(cur, addr, path, sizeof(path));
        if (r < 0)
            return r;
        return unix_sock_bind(e->usock, path) < 0 ? -98 : 0;
    }

    case SYSCALL_UNIX_LISTEN:
    {
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int fd = (int)arg1;
        int backlog = (int)arg2;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_UNIX_SOCK)
            return -88;
        return unix_sock_listen(e->usock, backlog) < 0 ? -22 : 0;
    }

    case SYSCALL_UNIX_ACCEPT:
    {
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int fd = (int)arg1;
        sa_un_t *addr = (sa_un_t *)arg2;
        uint32_t *addrlen = (uint32_t *)arg3;
        int flags = (int)arg4;
        int nonblock = !!(flags & UNIX_SOCK_NONBLOCK);
        int cloexec = !!(flags & UNIX_SOCK_CLOEXEC);
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_UNIX_SOCK)
            return -88;
        unix_sock_t *conn = unix_sock_accept(e->usock);
        if (!conn)
            return -11;
        int newfd = fd_alloc(cur->fd_table);
        if (newfd < 0)
        {
            unix_sock_free(conn);
            return -24;
        }
        fd_entry_t *ne = &cur->fd_table->entries[newfd];
        ne->used = 1;
        ne->type = FD_UNIX_SOCK;
        ne->cloexec = cloexec;
        ne->usock = conn;
        if (nonblock)
            unix_sock_set_nonblock(conn, 1);
        if (addr && addrlen)
        {
            uint32_t max_len = *addrlen;
            if (max_len >= sizeof(sa_un_t))
            {
                addr->family = UNIX_AF_LOCAL;
                unix_sock_getpeername(conn, addr->path, sizeof(addr->path));
            }
            *addrlen = sizeof(sa_un_t);
        }
        return newfd;
    }

    case SYSCALL_UNIX_CONNECT:
    {
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int fd = (int)arg1;
        const sa_un_t *addr = (const sa_un_t *)arg2;
        char path[UNIX_PATH_MAX];
        if (!addr)
            return -22;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_UNIX_SOCK)
            return -88;
        int r = unix_sock_copy_user_path(cur, addr, path, sizeof(path));
        if (r < 0)
            return r;
        return unix_sock_connect(e->usock, path) < 0 ? -111 : 0;
    }

    case SYSCALL_UNIX_SEND:
    {
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int fd = (int)arg1;
        const void *buf = (const void *)arg2;
        uint32_t len = (uint32_t)arg3;
        const sa_un_t *addr = (const sa_un_t *)arg4;
        char path[UNIX_PATH_MAX];
        const char *path_ptr = NULL;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_UNIX_SOCK)
            return -88;
        if (addr)
        {
            int rr = unix_sock_copy_user_path(cur, addr, path, sizeof(path));
            if (rr < 0)
                return rr;
            path_ptr = path;
        }
        int r = unix_sock_sendto(e->usock, buf, len, path_ptr);
        return r < 0 ? -32 : r;
    }

    case SYSCALL_UNIX_RECV:
    {
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int fd = (int)arg1;
        void *buf = (void *)arg2;
        uint32_t len = (uint32_t)arg3;
        sa_un_t *addr = (sa_un_t *)arg4;
        uint32_t *addrlen = (uint32_t *)arg5;
        char path[UNIX_PATH_MAX];
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_UNIX_SOCK)
            return -88;
        int r = unix_sock_recvfrom(e->usock, buf, len, path, sizeof(path));
        if (r >= 0 && addr && addrlen)
        {
            uint32_t max_len = *addrlen;
            if (max_len < sizeof(sa_un_t))
                return -22;
            addr->family = UNIX_AF_LOCAL;
            strncpy(addr->path, path, sizeof(addr->path) - 1);
            addr->path[sizeof(addr->path) - 1] = '\0';
            *addrlen = sizeof(sa_un_t);
        }
        return r < 0 ? -11 : r;
    }

    case SYSCALL_MEMFD_CREATE:
    {
        task_t *cur = sched_current_task();
        unsigned int mflags = (unsigned int)arg2;
        if (!cur || !cur->fd_table)
            return -22;
        if (mflags & ~3u)
            return -22;
        shm_obj_t *obj = shm_obj_create();
        if (!obj)
            return -12;
        int fd = fd_alloc(cur->fd_table);
        if (fd < 0)
        {
            shm_obj_release(obj);
            return -24;
        }
        fd_entry_t *fe = &cur->fd_table->entries[fd];
        memset(fe, 0, sizeof(*fe));
        fe->type = FD_SHM;
        fe->used = 1;
        fe->cloexec = (mflags & 1) != 0;
        fe->shm = obj;
        return fd;
    }

    case SYSCALL_EVENTFD:
    {
        task_t *cur = sched_current_task();
        int eflags = (int)arg2;
        if (!cur || !cur->fd_table)
            return -22;
        if (eflags & ~(ZEN_EFD_SEMAPHORE | ZEN_EFD_NONBLOCK | ZEN_FD_CLOEXEC_FLAG))
            return -22;
        eventfd_obj_t *obj = eventfd_obj_create((uint32_t)arg1, (eflags & ZEN_EFD_SEMAPHORE) != 0);
        if (!obj)
            return -12;
        int fd = fd_alloc(cur->fd_table);
        if (fd < 0)
        {
            eventfd_obj_release(obj);
            return -24;
        }
        fd_entry_t *fe = &cur->fd_table->entries[fd];
        memset(fe, 0, sizeof(*fe));
        fe->type = FD_EVENTFD;
        fe->used = 1;
        fe->cloexec = (eflags & ZEN_FD_CLOEXEC_FLAG) != 0;
        fe->nonblock = (eflags & ZEN_EFD_NONBLOCK) != 0;
        fe->eventfd = obj;
        return fd;
    }

    case SYSCALL_EPOLL_CREATE:
    {
        task_t *cur = sched_current_task();
        int eflags = (int)arg1;
        if (!cur || !cur->fd_table)
            return -22;
        if (eflags & ~ZEN_FD_CLOEXEC_FLAG)
            return -22;
        epoll_obj_t *obj = epoll_obj_create();
        if (!obj)
            return -12;
        int fd = fd_alloc(cur->fd_table);
        if (fd < 0)
        {
            epoll_obj_release(obj);
            return -24;
        }
        fd_entry_t *fe = &cur->fd_table->entries[fd];
        memset(fe, 0, sizeof(*fe));
        fe->type = FD_EPOLL;
        fe->used = 1;
        fe->cloexec = (eflags & ZEN_FD_CLOEXEC_FLAG) != 0;
        fe->epoll = obj;
        return fd;
    }

    case SYSCALL_EPOLL_CTL:
    {
        task_t *cur = sched_current_task();
        int epfd = (int)arg1;
        int op = (int)arg2;
        int fd = (int)arg3;
        zen_epoll_event_t *ev = (zen_epoll_event_t *)arg4;
        if (!cur || !cur->fd_table)
            return -22;
        if (epfd < 0 || epfd >= TASK_MAX_FDS || fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *ee = &cur->fd_table->entries[epfd];
        if (!ee->used)
            return -9;
        if (ee->type != FD_EPOLL || fd == epfd)
            return -22;

        int type = FD_STDIO;
        void *obj = NULL;
        if (fd >= 3 || cur->fd_table->entries[fd].used)
        {
            fd_entry_t *te = &cur->fd_table->entries[fd];
            if (!te->used)
                return -9;
            type = te->type;
            if (type != FD_STDIO)
                obj = (void *)te->file;
        }
        if (!epoll_type_ok(type))
            return type == FD_EPOLL ? -22 : -1;
        if (op != 2 && !ev)
            return -22;
        return epoll_obj_ctl(ee->epoll, op, fd, type, obj, ev ? ev->events : 0, ev ? ev->data : 0);
    }

    case SYSCALL_EPOLL_WAIT:
    {
        task_t *cur = sched_current_task();
        int epfd = (int)arg1;
        zen_epoll_event_t *out = (zen_epoll_event_t *)arg2;
        int maxev = (int)arg3;
        int timeout = (int)arg4;
        if (!cur || !cur->fd_table || !out || maxev <= 0 || maxev > EPOLL_MAX_ITEMS)
            return -22;
        if (epfd < 0 || epfd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *ee = &cur->fd_table->entries[epfd];
        if (!ee->used)
            return -9;
        if (ee->type != FD_EPOLL)
            return -22;

        epoll_obj_t *ep = ee->epoll;
        epoll_obj_retain(ep);
        int ready = epoll_collect(cur, ep, out, maxev, 0);
        if (!ready && timeout != 0)
        {
            uint64_t deadline = 0;
            if (timeout > 0)
                deadline = sched_now_ticks() + ((uint64_t)timeout * SCHED_HZ + 999) / 1000;
            for (;;)
            {
                uint32_t seq = sched_io_seq();
                ready = epoll_collect(cur, ep, out, maxev, 0);
                if (ready)
                    break;
                if (timeout > 0 && sched_now_ticks() >= deadline)
                    break;
                if (signal_interrupts(cur))
                {
                    ready = -4;
                    break;
                }
                sched_wait_io(seq, 10);
            }
        }
        epoll_obj_release(ep);
        return ready;
    }

    case SYSCALL_UNIX_SENDMSG:
    {
        task_t *cur = sched_current_task();
        zen_unix_msg_t *msg = (zen_unix_msg_t *)arg2;
        int fd = (int)arg1;
        if (!cur || !cur->fd_table || !msg)
            return -22;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_UNIX_SOCK)
            return -88;
        if (msg->nfds > UNIX_SCM_MAX || msg->iovlen > 1024)
            return -22;

        zen_iovec_t *iov = (zen_iovec_t *)msg->iov;
        uint64_t total = 0;
        for (uint64_t i = 0; i < msg->iovlen; i++)
            total += iov[i].len;
        if (total > UNIX_BUF_SIZE)
            return -90;

        uint8_t *kbuf = (uint8_t *)kmalloc(total ? total : 1);
        if (!kbuf)
            return -12;
        uint64_t off = 0;
        for (uint64_t i = 0; i < msg->iovlen; i++)
        {
            memcpy(kbuf + off, iov[i].base, iov[i].len);
            off += iov[i].len;
        }

        fd_entry_t *ents = NULL;
        uint32_t cloned = 0;
        if (msg->nfds)
        {
            const int *ufds = (const int *)msg->fds;
            ents = (fd_entry_t *)kmalloc(sizeof(fd_entry_t) * msg->nfds);
            if (!ents)
            {
                kfree(kbuf);
                return -12;
            }
            memset(ents, 0, sizeof(fd_entry_t) * msg->nfds);
            for (uint32_t i = 0; i < msg->nfds; i++)
            {
                int sfd = ufds[i];
                if (sfd < 0 || sfd >= TASK_MAX_FDS || !cur->fd_table->entries[sfd].used ||
                    fd_entry_clone(&ents[i], &cur->fd_table->entries[sfd], 0) < 0)
                {
                    for (uint32_t j = 0; j < cloned; j++)
                        fd_entry_release(&ents[j]);
                    kfree(ents);
                    kfree(kbuf);
                    return -9;
                }
                cloned++;
            }
        }

        char path[UNIX_PATH_MAX];
        const char *path_ptr = NULL;
        if (msg->name)
        {
            int rr = unix_sock_copy_user_path(cur, (const sa_un_t *)msg->name, path, sizeof(path));
            if (rr < 0)
            {
                for (uint32_t j = 0; j < cloned; j++)
                    fd_entry_release(&ents[j]);
                if (ents)
                    kfree(ents);
                kfree(kbuf);
                return rr;
            }
            path_ptr = path;
        }

        int nonblock = e->usock->nonblock || (msg->flags & ZEN_MSG_DONTWAIT);
        int r = unix_sock_send_msg(e->usock, kbuf, total, ents, msg->nfds, path_ptr, nonblock);
        if (r < 0)
        {
            for (uint32_t j = 0; j < cloned; j++)
                fd_entry_release(&ents[j]);
            if (ents)
                kfree(ents);
        }
        kfree(kbuf);
        return r;
    }

    case SYSCALL_UNIX_RECVMSG:
    {
        task_t *cur = sched_current_task();
        zen_unix_msg_t *msg = (zen_unix_msg_t *)arg2;
        int fd = (int)arg1;
        if (!cur || !cur->fd_table || !msg)
            return -22;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_UNIX_SOCK)
            return -88;
        if (msg->iovlen > 1024)
            return -22;

        zen_iovec_t *iov = (zen_iovec_t *)msg->iov;
        uint64_t cap = 0;
        for (uint64_t i = 0; i < msg->iovlen; i++)
            cap += iov[i].len;
        if (cap > UNIX_BUF_SIZE)
            cap = UNIX_BUF_SIZE;

        uint8_t *kbuf = (uint8_t *)kmalloc(cap ? cap : 1);
        if (!kbuf)
            return -12;

        fd_entry_t ents[UNIX_SCM_MAX];
        uint32_t max_fds = msg->fds && msg->nfds ? (msg->nfds < UNIX_SCM_MAX ? msg->nfds : UNIX_SCM_MAX) : 0;
        uint32_t got = 0;
        int out_flags = 0;
        char path[UNIX_PATH_MAX];
        path[0] = '\0';
        int nonblock = e->usock->nonblock || (msg->flags & ZEN_MSG_DONTWAIT);

        int r = unix_sock_recv_msg(e->usock, kbuf, cap, max_fds ? (void *)ents : NULL, max_fds, &got, &out_flags,
                                   path, sizeof(path), nonblock);
        if (r < 0)
        {
            kfree(kbuf);
            return r;
        }

        uint64_t off = 0;
        for (uint64_t i = 0; i < msg->iovlen && off < (uint64_t)r; i++)
        {
            uint64_t n = iov[i].len;
            if (n > (uint64_t)r - off)
                n = (uint64_t)r - off;
            if (vm_copy_to_user(iov[i].base, kbuf + off, n) < 0)
            {
                for (uint32_t j = 0; j < got; j++)
                    fd_entry_release(&ents[j]);
                kfree(kbuf);
                return -14;
            }
            off += n;
        }
        kfree(kbuf);

        int cloexec = (msg->flags & ZEN_MSG_CMSG_CLOEXEC) != 0;
        int *ufds = (int *)msg->fds;
        uint32_t installed = 0;
        for (uint32_t i = 0; i < got; i++)
        {
            int nfd = fd_alloc(cur->fd_table);
            if (nfd < 0)
            {
                fd_entry_release(&ents[i]);
                out_flags |= ZEN_MSG_CTRUNC;
                continue;
            }
            cur->fd_table->entries[nfd] = ents[i];
            cur->fd_table->entries[nfd].cloexec = cloexec;
            ufds[installed++] = nfd;
        }

        msg->nfds = installed;
        msg->flags = out_flags;
        if (msg->name && msg->namelen >= sizeof(sa_un_t))
        {
            sa_un_t *addr = (sa_un_t *)msg->name;
            addr->family = UNIX_AF_LOCAL;
            strncpy(addr->path, path, sizeof(addr->path) - 1);
            addr->path[sizeof(addr->path) - 1] = '\0';
            msg->namelen = sizeof(sa_un_t);
        }
        return r;
    }

    case SYSCALL_UNIX_SHUTDOWN:
    {
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int fd = (int)arg1;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (!e->used || e->type != FD_UNIX_SOCK)
            return -88;
        unix_sock_shutdown(e->usock);
        return 0;
    }

    case SYSCALL_GETSOCKNAME:
    {
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int fd = (int)arg1;
        sa_un_t *addr = (sa_un_t *)arg2;
        uint32_t max_len = (uint32_t)arg3;
        uint32_t *actual_len = (uint32_t *)arg4;
        if (!addr)
            return -22;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (e->used && e->type == FD_INET_SOCK)
        {
            zen_sockaddr_in_t *in = (zen_sockaddr_in_t *)arg2;
            uint16_t port = 0;
            if (max_len < sizeof(zen_sockaddr_in_t))
                return -22;
            memset(in, 0, sizeof(*in));
            int r = zsock_names(e->isock, 0, in->sin_addr, &port);
            if (r < 0)
                return (uint64_t)(int64_t)r;
            in->sin_family = 2;
            in->sin_port = htons(port);
            if (actual_len)
                *actual_len = sizeof(zen_sockaddr_in_t);
            return 0;
        }
        if (!e->used || e->type != FD_UNIX_SOCK)
            return -88;
        if (max_len < sizeof(sa_un_t))
            return -22;
        addr->family = 1;
        unix_sock_getsockname(e->usock, addr->path, sizeof(addr->path));
        if (actual_len)
            *actual_len = sizeof(sa_un_t);
        return 0;
    }

    case SYSCALL_GETPEERNAME:
    {
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int fd = (int)arg1;
        sa_un_t *addr = (sa_un_t *)arg2;
        uint32_t max_len = (uint32_t)arg3;
        uint32_t *actual_len = (uint32_t *)arg4;
        if (!addr)
            return -22;
        if (fd < 0 || fd >= TASK_MAX_FDS)
            return -9;
        fd_entry_t *e = &cur->fd_table->entries[fd];
        if (e->used && e->type == FD_INET_SOCK)
        {
            zen_sockaddr_in_t *in = (zen_sockaddr_in_t *)arg2;
            uint16_t port = 0;
            if (max_len < sizeof(zen_sockaddr_in_t))
                return -22;
            memset(in, 0, sizeof(*in));
            int r = zsock_names(e->isock, 1, in->sin_addr, &port);
            if (r < 0)
                return (uint64_t)(int64_t)r;
            in->sin_family = 2;
            in->sin_port = htons(port);
            if (actual_len)
                *actual_len = sizeof(zen_sockaddr_in_t);
            return 0;
        }
        if (!e->used || e->type != FD_UNIX_SOCK)
            return -88;
        if (max_len < sizeof(sa_un_t))
            return -22;
        addr->family = 1;
        unix_sock_getpeername(e->usock, addr->path, sizeof(addr->path));
        if (actual_len)
            *actual_len = sizeof(sa_un_t);
        return 0;
    }

    case SYSCALL_UNIX_SOCKETPAIR:
    {
        task_t *cur = sched_current_task();
        if (!cur || !cur->fd_table)
            return -1;
        int domain = (int)arg1;
        int type = (int)arg2;
        int *sv = (int *)arg3;
        int base_type = type & 0xF;
        int nonblock = !!(type & UNIX_SOCK_NONBLOCK);
        int cloexec = !!(type & UNIX_SOCK_CLOEXEC);
        if (!sv)
            return -22;
        if (domain != UNIX_AF_LOCAL)
            return -97;
        if (base_type != UNIX_SOCK_STREAM && base_type != UNIX_SOCK_DGRAM && base_type != UNIX_SOCK_SEQPACKET)
            return -93;
        int fd0 = fd_alloc(cur->fd_table);
        if (fd0 < 0)
            return -24;
        cur->fd_table->entries[fd0].used = 1;
        int fd1 = fd_alloc(cur->fd_table);
        if (fd1 < 0)
        {
            cur->fd_table->entries[fd0].used = 0;
            return -24;
        }
        cur->fd_table->entries[fd1].used = 1;
        unix_sock_t *a = NULL;
        unix_sock_t *b = NULL;
        if (unix_sock_socketpair(base_type, nonblock, &a, &b) < 0)
        {
            cur->fd_table->entries[fd0].used = 0;
            cur->fd_table->entries[fd1].used = 0;
            return -12;
        }
        fd_entry_t *e0 = &cur->fd_table->entries[fd0];
        fd_entry_t *e1 = &cur->fd_table->entries[fd1];
        memset(e0, 0, sizeof(*e0));
        memset(e1, 0, sizeof(*e1));
        e0->used = 1;
        e0->type = FD_UNIX_SOCK;
        e0->cloexec = cloexec;
        e0->usock = a;
        e1->used = 1;
        e1->type = FD_UNIX_SOCK;
        e1->cloexec = cloexec;
        e1->usock = b;
        sv[0] = fd0;
        sv[1] = fd1;
        return 0;
    }

    default:
        log("Unknown syscall: %lu", 2, 0, num);
        return -1;
    }
}