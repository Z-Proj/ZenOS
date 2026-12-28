/**
 * 
 * @file : /src/kernel/sched.h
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

#ifndef SCHED_H
#define SCHED_H

#include <stdint.h>
typedef int64_t pid_t;
#include "../cpu/isr.h"
#include "../cpu/sse_fpu.h"
#include "../libk/core/mem.h"
#include "../libk/core/fd.h"
#include "../libk/core/syscall.h"
#include "signal.h"

#define TASK_STACK_SIZE (64 * 1024)
#define USER_STACK_SIZE (256 * 1024)
#define USER_STACK_PREMAP (64 * 1024)
#define TIME_SLICE 2
#define USER_STACK_GROW_MAX (8 * 1024 * 1024)
#define SCHED_HZ 200
#define MAX_TASKS 2048
#define SCHED_IPI_VECTOR IRQ3
#define TASK_NO_PARENT UINT64_MAX

typedef enum
{
    TASK_READY,
    TASK_RUNNING,
    TASK_BLOCKED,
    TASK_DEAD
} task_state_t;

#define CRED_GROUPS 16

typedef struct cred
{
    uint32_t uid, euid, suid;
    uint32_t gid, egid, sgid;
    uint32_t ngroups;
    uint32_t groups[CRED_GROUPS];
} cred_t;

typedef struct task
{
    uint64_t pid;
    char name[64];
    task_state_t state;
    registers_t regs;
    uint64_t kernel_stack;
    uint64_t user_stack;
    uint64_t stack_size;
    uint64_t time_slice_remaining;
    int is_kernel_task;
    int is_idle_task;
    uint8_t owns_user_pages;
    page_table_t *pml4;
    uint64_t heap_brk;
    uint64_t mmap_base;
    int argc;
    char **argv;
    int exit_code;
    int term_sig;
    fd_table_t *fd_table;
    char **envp;
    uint64_t parent_pid;
    uint64_t pgid;
    uint64_t sid;
    uint8_t stop_reported;
    int wait_status;
    int64_t wait_pid_target;
    int wait_options;
    pid_t wait_result_pid;
    uint8_t waiting_on_pid;
    uint8_t wait_collected;
    uint32_t userspace_faults;
    uint64_t last_userspace_fault;

    uint64_t futex_wait_addr;
    int futex_woken;
    zen_sigaction_t sighandlers[NSIG];
    uint64_t sig_pending;
    uint64_t sig_mask;
    uint64_t sig_saved_mask;
    int sig_restore_mask;
    uint64_t sig_trampoline;
    uint64_t sas_sp;
    uint64_t sas_size;
    uint64_t user_fs_base;
    uint64_t user_gs_base;
    int32_t pinned_cpu;
    int32_t running_cpu;
    int32_t last_cpu;
    uint64_t wake_tick;
    uint64_t itimer_next;
    uint64_t itimer_interval;
    uint8_t sleeping;
    uint8_t stopped;
    const void *wait_chan;
    char cwd[256];
    char exe[256];
    uint32_t umask;
    cred_t cred;
    uint8_t fpu_state[FPU_STATE_SIZE] __attribute__((aligned(FPU_STATE_ALIGN)));
    uint64_t utime;
    uint64_t stime;
    uint64_t start_tick;
    uint64_t tgid;
    int sched_policy;
    int nice;
    struct task *group_leader;
    int group_threads;
    uint8_t is_thread;
    uint8_t clean_exit;
    uint8_t group_killed;
    uint8_t chld_notified;
    void *futex_pml4;
    struct task *next;
} task_t;

typedef struct proc_snap
{
    uint64_t pid;
    uint64_t ppid;
    uint64_t pgid;
    uint64_t sid;
    uint64_t vsize;
    uint64_t rss;
    uint64_t sig_pending;
    uint64_t sig_mask;
    uint32_t threads;
    uint32_t cpu;
    uint8_t kernel;
    uint64_t utime;
    uint64_t stime;
    uint64_t start_tick;
    char state;
    char name[64];
    int cmdlen;
    char cmdline[512];
    char exe[256];
    char cwd[256];
} proc_snap_t;

void sched_init(void);
void sched_start(void);
void sched_ap_entry(void);
task_t *task_create(void (*entry)(void), const char *name);
task_t *task_create_user(void (*entry)(void), const char *name, page_table_t *pml4, uint64_t user_rsp, int argc, char **argv, char **envp);
task_t *task_create_user_from_parent(void (*entry)(void), const char *name, page_table_t *pml4, uint64_t user_rsp, int argc, char **argv, char **envp, task_t *parent);
void sched_yield(void);
void sched_sleep_ms(uint32_t ms);
void sched_backoff(int *spins);
uint32_t sched_io_seq(void);
void sched_wait_io(uint32_t seq, uint32_t timeout_ms);
void sched_wake_io(void);
void sched_kick_idle(void);
void sched_stop_current(void);
void sched_reap_drain(void);
uint64_t sched_now_ticks(void);
uint32_t sched_cpu_busy_pct(uint32_t cpu);
void sched_cpu_times(uint32_t cpu, uint64_t *user, uint64_t *sys, uint64_t *idle);
uint32_t sched_cpu_count(void);
uint32_t sched_task_count(void);
void sched_loadavg(uint64_t out[3]);
void sched_abort_current(int exit_code) __attribute__((noreturn));
void sched_abort_signal(int sig) __attribute__((noreturn));
void sched_tick(registers_t *irq_regs);
task_t *sched_current_task(void);
task_t *sched_get_task_list(void);
uint32_t sched_list_tasks(task_info_t *infos, uint32_t max_count);
int sched_futex_wait(volatile uint32_t *uaddr, uint32_t expected, int64_t timeout_ms);
pid_t sched_clone_thread(uint64_t entry, uint64_t stack, uint64_t tcb);
task_t *task_vm_owner(task_t *t);
void sched_kill_other_threads(task_t *self);
uint64_t task_tgid(task_t *t);
int sched_get_cred(uint64_t pid, cred_t *out);
uint32_t sched_futex_wake(volatile uint32_t *uaddr, uint32_t count);
int sched_kill(uint64_t pid);
int sched_policy_of(uint64_t pid, int policy);
int sched_nice(int which, uint64_t who, int *nice, int set);
int sched_wait_pid(int64_t pid, int *status, int options);
pid_t sched_fork(uint64_t syscall_frame_ptr);
int sched_signal(uint64_t pid, int sig);
void sched_itimer(int set, uint64_t value, uint64_t interval, uint64_t *old_value, uint64_t *old_interval);
int sched_signal_pgrp(uint64_t pgid, int sig);
int sched_signal_all(int sig);
int sched_proc_snapshot(uint64_t pid, proc_snap_t *out);
void sched_pml4_barrier(void);
uint32_t sched_proc_list(uint64_t *pids, uint32_t max);
int sched_signal_slave_holders(const void *pty, int sig);
int sched_getpgid(uint64_t pid, uint64_t *pgid, uint64_t *sid);
int sched_setpgid(uint64_t pid, uint64_t pgid);
int64_t sched_setsid(void);
void sched_set_active_pml4(page_table_t *pml4);
extern void task_switch(registers_t *old_regs, registers_t *new_regs);

void sched_cpu_usage(int thread_only, uint64_t *utime, uint64_t *stime);

#endif
