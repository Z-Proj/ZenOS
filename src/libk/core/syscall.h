/**
 * 
 * @file : /src/libk/core/syscall.h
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

#ifndef SYSCALL_H
#define SYSCALL_H

#include <stdint.h>
#include "mem.h"

#define SYSCALL_EXEC             0
#define SYSCALL_EXIT             1
#define SYSCALL_GETPID           2
#define SYSCALL_GETKEY           3
#define SYSCALL_PRINTS           4
#define SYSCALL_MOUSE_X          5
#define SYSCALL_MOUSE_Y          6
#define SYSCALL_MOUSE_BTN        7
#define SYSCALL_SPEAKER          8
#define SYSCALL_SPEAKER_OFF      9
#define SYSCALL_OPEN             10
#define SYSCALL_READ             11
#define SYSCALL_WRITE            12
#define SYSCALL_CLOSE            13
#define SYSCALL_LSEEK            14
#define SYSCALL_CREATE           15
#define SYSCALL_DELETE           16
#define SYSCALL_STAT             17
#define SYSCALL_FSTAT            18
#define SYSCALL_CHDIR            19
#define SYSCALL_GETCWD           20
#define SYSCALL_MKDIR            21
#define SYSCALL_RMDIR            22
#define SYSCALL_BRK              23
#define SYSCALL_SBRK             24
#define SYSCALL_MMAP             25
#define SYSCALL_MUNMAP           26
#define SYSCALL_GETTIMEOFDAY     27
#define SYSCALL_CLOCK_GETTIME    28
#define SYSCALL_NANOSLEEP        29
#define SYSCALL_SLEEP            30
#define SYSCALL_SOCKET_CREATE    31
#define SYSCALL_SOCKET_OPEN      32
#define SYSCALL_SOCKET_READ      33
#define SYSCALL_SOCKET_WRITE     34
#define SYSCALL_SOCKET_CLOSE     35
#define SYSCALL_SOCKET_DELETE    36
#define SYSCALL_SOCKET_EXISTS    37
#define SYSCALL_SOCKET_AVAILABLE 38
#define SYSCALL_UNAME            39
#define SYSCALL_LOG              40
#define SYSCALL_SHUTDOWN         41
#define SYSCALL_REBOOT           42
#define SYSCALL_YIELD            43
#define SYSCALL_LS               44
#define SYSCALL_GET_FRAMEBUFFER  45
#define SYSCALL_IS_FOCUSED       46
#define SYSCALL_KILL             47
#define SYSCALL_WAIT_PID         48
#define SYSCALL_LIST_TASKS       49
#define SYSCALL_HALT             50
#define SYSCALL_FORK             51
#define SYSCALL_PIPE             52
#define SYSCALL_DUP              53
#define SYSCALL_DUP2             54
#define SYSCALL_OPENDIR          55
#define SYSCALL_READDIR          56
#define SYSCALL_CLOSEDIR         57
#define SYSCALL_SIGACTION        58
#define SYSCALL_SIGRETURN        59
#define SYSCALL_SIGPROCMASK      60
#define SYSCALL_SOCKET           61
#define SYSCALL_CONNECT          62
#define SYSCALL_SEND             63
#define SYSCALL_RECV             64
#define SYSCALL_CLOSESOCKET      65
#define SYSCALL_GETHOSTBYNAME    66
#define SYSCALL_FUTEX            67
#define SYSCALL_PTY_OPEN         68  
#define SYSCALL_IOCTL            69  
#define SYSCALL_SHM_CREATE       70
#define SYSCALL_SHM_OPEN         71
#define SYSCALL_SHM_CLOSE        72
#define SYSCALL_SET_FOCUS        73
#define SYSCALL_ARCH_PRCTL       74
#define SYSCALL_MPROTECT         75
#define SYSCALL_UNIX_SOCKET      76
#define SYSCALL_UNIX_BIND        77
#define SYSCALL_UNIX_LISTEN      78
#define SYSCALL_UNIX_ACCEPT      79
#define SYSCALL_UNIX_CONNECT     80
#define SYSCALL_UNIX_SEND        81
#define SYSCALL_UNIX_RECV        82
#define SYSCALL_UNIX_SHUTDOWN    83
#define SYSCALL_GETSOCKNAME      84
#define SYSCALL_SPAWN            85
#define SYSCALL_GETPEERNAME      86
#define SYSCALL_UNIX_SOCKETPAIR  87
#define SYSCALL_RENAME           88
#define SYSCALL_FTRUNCATE        89
#define SYSCALL_FSYNC            90
#define SYSCALL_STATFS           91
#define SYSCALL_FSTATFS          92
#define SYSCALL_PRCTL            93
#define SYSCALL_SYSINFO          94
#define SYSCALL_SCHED_GETAFFINITY 95
#define SYSCALL_SCHED_SETAFFINITY 96
#define SYSCALL_GETUID           97
#define SYSCALL_GETGID           98
#define SYSCALL_GETEUID          99
#define SYSCALL_GETEGID          100
#define SYSCALL_GETPPID          101
#define SYSCALL_POLL            102
#define SYSCALL_MOUSE_SET_POS   103
#define SYSCALL_SETPGID         104
#define SYSCALL_GETPGID         105
#define SYSCALL_GETSID          106
#define SYSCALL_SETSID          107
#define SYSCALL_CPUSTAT         108
#define SYSCALL_GETSOCKOPT      109
#define SYSCALL_SOCK_SHUTDOWN   110
#define SYSCALL_CLONE_THREAD    111
#define SYSCALL_THREAD_EXIT     112
#define SYSCALL_GETTID          113
#define SYSCALL_TGKILL          114
#define SYSCALL_PING            115
#define SYSCALL_POWERINFO       116
#define SYSCALL_FB_CLAIM        117
#define SYSCALL_FDFLAGS         118
#define ZEN_TIOCGWINSZ  0x5413  
#define ZEN_TIOCSWINSZ  0x5414  
#define ZEN_TIOCSPTYGID 0x5420
#ifndef ZEN_TCSBRK
#define ZEN_TCSBRK 0x5409
#define SYSCALL_SCHED_SETSCHEDULER 138
#define SYSCALL_SCHED_GETSCHEDULER 139
#define SYSCALL_MLOCK            140
#define SYSCALL_SETPRIORITY      141
#define SYSCALL_GETPRIORITY      142
#define SYSCALL_GETRUSAGE        143
#define SYSCALL_SIGTIMEDWAIT     144

#endif
#ifndef ZEN_TCXONC
#define ZEN_TCXONC 0x540A
#endif
#ifndef ZEN_TCFLSH
#define ZEN_TCFLSH 0x540B
#endif
#ifndef ZEN_TIOCEXCL
#define ZEN_TIOCEXCL 0x540C
#endif
#ifndef ZEN_TIOCNXCL
#define ZEN_TIOCNXCL 0x540D
#endif
#ifndef ZEN_TIOCSCTTY
#define ZEN_TIOCSCTTY 0x540E
#endif
#ifndef ZEN_TIOCGPGRP
#define ZEN_TIOCGPGRP 0x540F
#endif
#ifndef ZEN_TIOCSPGRP
#define ZEN_TIOCSPGRP 0x5410
#endif
#ifndef ZEN_TIOCOUTQ
#define ZEN_TIOCOUTQ 0x5411
#endif
#ifndef ZEN_FIONBIO
#define ZEN_FIONBIO 0x5421
#endif
#ifndef ZEN_TIOCNOTTY
#define ZEN_TIOCNOTTY 0x5422
#endif
#ifndef ZEN_TIOCGETD
#define ZEN_TIOCGETD 0x5424
#endif
#ifndef ZEN_TIOCGSID
#define ZEN_TIOCGSID 0x5429
#endif
#ifndef ZEN_NOFLSH
#define ZEN_NOFLSH 0x00000080
#endif
#define ZEN_TCGETS      0x5401
#define ZEN_TCSETS      0x5402
#define ZEN_TCSETSW     0x5403
#define ZEN_TCSETSF     0x5404
#define ZEN_FIONREAD    0x541B
#define ZEN_NCCS        19
#define ZEN_IGNBRK      0x00000001
#define ZEN_BRKINT      0x00000002
#define ZEN_IGNPAR      0x00000004
#define ZEN_PARMRK      0x00000008
#define ZEN_INPCK       0x00000010
#define ZEN_ISTRIP      0x00000020
#define ZEN_INLCR       0x00000040
#define ZEN_IGNCR       0x00000080
#define ZEN_ICRNL       0x00000100
#define ZEN_IXON        0x00000400
#define ZEN_OPOST       0x00000001
#define ZEN_ONLCR       0x00000004
#define ZEN_CS8         0x00000030
#define ZEN_CREAD       0x00000080
#define ZEN_ISIG        0x00000001
#define ZEN_ICANON      0x00000002
#define ZEN_ECHO        0x00000008
#define ZEN_ECHOE       0x00000010
#define ZEN_ECHOK       0x00000020
#define ZEN_IEXTEN      0x00008000
#define ZEN_VINTR       0
#define ZEN_VQUIT       1
#define ZEN_VERASE      2
#define ZEN_VKILL       3
#define ZEN_VEOF        4
#define ZEN_VTIME       5
#define ZEN_VMIN        6
#define ZEN_VSTART      8
#define ZEN_VSTOP       9
#define ZEN_VSUSP       10

typedef struct {
    uint32_t c_iflag;
    uint32_t c_oflag;
    uint32_t c_cflag;
    uint32_t c_lflag;
    uint8_t  c_line;
    uint8_t  c_cc[ZEN_NCCS];
    uint32_t c_ispeed;
    uint32_t c_ospeed;
} zen_termios_t;

typedef struct {
    uint16_t ws_row;
    uint16_t ws_col;
    uint16_t ws_xpixel;
    uint16_t ws_ypixel;
} zen_winsize_t;

#define FUTEX_WAIT               0  
#define FUTEX_WAKE               1  

#define ARCH_SET_GS              0x1001
#define ARCH_SET_FS              0x1002
#define ARCH_GET_FS              0x1003
#define ARCH_GET_GS              0x1004

typedef struct {
    uint16_t sin_family;
    uint16_t sin_port;
    uint8_t  sin_addr[4];
    uint8_t  sin_zero[8];
} zen_sockaddr_in_t;

void syscall_retain_special_user_mappings(page_table_t *pml4);
void syscall_release_special_user_mappings(page_table_t *pml4);


typedef struct {
    uint32_t st_dev;        
    uint32_t st_ino;        
    uint32_t st_mode;       
    uint32_t st_nlink;      
    uint32_t st_uid;        
    uint32_t st_gid;        
    uint32_t st_rdev;       
    uint64_t st_size;       
    uint64_t st_blksize;    
    uint64_t st_blocks;     
    uint64_t st_atime;      
    uint64_t st_mtime;      
    uint64_t st_ctime;      
} stat_t;

typedef struct {
    uint64_t f_type;
    uint64_t f_bsize;
    uint64_t f_blocks;
    uint64_t f_bfree;
    uint64_t f_bavail;
    uint64_t f_files;
    uint64_t f_ffree;
    uint64_t f_fsid;
    uint64_t f_namelen;
    uint64_t f_frsize;
    uint64_t f_flags;
} statfs_t;

typedef struct {
    int64_t uptime;
    uint64_t loads[3];
    uint64_t totalram;
    uint64_t freeram;
    uint64_t sharedram;
    uint64_t bufferram;
    uint64_t totalswap;
    uint64_t freeswap;
    uint16_t procs;
    uint64_t totalhigh;
    uint64_t freehigh;
    uint32_t mem_unit;
} sysinfo_t;

typedef struct {
    uint32_t ncpu;
    uint32_t busy_pct[16];
} cpustat_t;

typedef struct {
    uint64_t addr;
    uint64_t width;
    uint64_t height;
    uint8_t  bpp;
    uint32_t pitch; 
} fb_info_t;

typedef struct {
    uint64_t d_ino;
    uint8_t  d_type;
    char     d_name[256];
} zen_dirent_t;

typedef struct {
    int64_t tv_sec;
    int64_t tv_usec;
} timeval_t;

typedef struct {
    int64_t tv_sec;
    int64_t tv_nsec;
} timespec_t;

typedef struct {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
} utsname_t;

typedef struct {
    uint64_t pid;
    char name[64];
} task_info_t;

#define SHM_NAME_MAX 64
#define SHM_MAX      32

typedef struct {
    uint64_t addr;
    uint64_t size;
} shm_info_t;

#define SYSCALL_FCHDIR 145
#define SYSCALL_FLOCK 146
#define SYSCALL_FCNTL_LOCK 147
#define SYSCALL_SENDFILE 148
#define SYSCALL_INOTIFY_INIT 149
#define SYSCALL_INOTIFY_ADD 150
#define SYSCALL_INOTIFY_RM 151
#define SYSCALL_SIGALTSTACK 119
#define SYSCALL_GETRLIMIT 120
#define SYSCALL_UTIME           121
#define SYSCALL_UMASK           122
#define SYSCALL_SIGPENDING      123
#define SYSCALL_MMAP_FD         124
#define SYSCALL_UNIX_SENDMSG    125
#define SYSCALL_UNIX_RECVMSG    126
#define SYSCALL_MEMFD_CREATE    127
#define SYSCALL_EVENTFD         128
#define SYSCALL_EPOLL_CREATE    129
#define SYSCALL_EPOLL_CTL       130
#define SYSCALL_EPOLL_WAIT      131
#define SYSCALL_MADVISE         132
#define SYSCALL_MREMAP          133
#define SYSCALL_READLINK        134
#define SYSCALL_LSTAT           135
#define SYSCALL_POWER           136
#define SYSCALL_SIGSUSPEND      137
#define SYSCALL_SETITIMER       200
#define SYSCALL_SYMLINK          201
#define SYSCALL_LINK             202
#define SYSCALL_CHMOD            203
#define SYSCALL_SETRESUID 205
#define SYSCALL_SETRESGID 206
#define SYSCALL_GETRESUID 207
#define SYSCALL_GETRESGID 208
#define SYSCALL_SETGROUPS 209
#define SYSCALL_GETGROUPS 210
#define SYSCALL_ACCESS 211
#define SYSCALL_CHOWN            204

void init_syscalls(void);
void syscall_prepare_user_return(uint64_t gs_base);
void syscall_prepare_sysret_return(uint64_t gs_base);
uint64_t syscall_handler(uint64_t num, uint64_t arg1, uint64_t arg2, uint64_t arg3, uint64_t arg4, uint64_t arg5, uint64_t frame_ptr);

int tty_console_ioctl(unsigned long req, void *argp);
int tty_console_intercept(char c);
void tty_daemon(void);

#endif