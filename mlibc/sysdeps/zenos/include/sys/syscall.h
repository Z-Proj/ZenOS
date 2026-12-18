#ifndef _SYS_SYSCALL_H
#define _SYS_SYSCALL_H

#ifdef __cplusplus
extern "C" {
#endif

#define SYS_sched_yield 24
#define SYS_getpid 39
#define SYS_kill 62
#define SYS_getdents64 217
#define SYS_gettid 186
#define SYS_tgkill 234

#define __NR_sched_yield SYS_sched_yield
#define __NR_getpid SYS_getpid
#define __NR_kill SYS_kill
#define __NR_getdents64 SYS_getdents64
#define __NR_gettid SYS_gettid
#define __NR_tgkill SYS_tgkill

long syscall(long __number, ...);

#ifdef __cplusplus
}
#endif

#endif
