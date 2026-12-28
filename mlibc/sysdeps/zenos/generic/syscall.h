#ifndef MLIBC_ZENOS_SYSCALL_H
#define MLIBC_ZENOS_SYSCALL_H

#include <stdint.h>

#define ZENOS_SYSCALL_EXEC 0
#define ZENOS_SYSCALL_EXIT 1
#define ZENOS_SYSCALL_GETPID 2
#define ZENOS_SYSCALL_OPEN 10
#define ZENOS_SYSCALL_READ 11
#define ZENOS_SYSCALL_WRITE 12
#define ZENOS_SYSCALL_CLOSE 13
#define ZENOS_SYSCALL_LSEEK 14
#define ZENOS_SYSCALL_DELETE 16
#define ZENOS_SYSCALL_STAT 17
#define ZENOS_SYSCALL_FSTAT 18
#define ZENOS_SYSCALL_CHDIR 19
#define ZENOS_SYSCALL_GETCWD 20
#define ZENOS_SYSCALL_MKDIR 21
#define ZENOS_SYSCALL_RMDIR 22
#define ZENOS_SYSCALL_MMAP 25
#define ZENOS_SYSCALL_MUNMAP 26
#define ZENOS_SYSCALL_CLOCK_GETTIME 28
#define ZENOS_SYSCALL_NANOSLEEP 29
#define ZENOS_SYSCALL_UNAME 39
#define ZENOS_SYSCALL_GETRUSAGE 143
#define ZENOS_SYSCALL_LOG 40
#define ZENOS_SYSCALL_YIELD 43
#define ZENOS_SYSCALL_KILL 47
#define ZENOS_SYSCALL_WAIT_PID 48
#define ZENOS_WAIT_NOEXIT 0x20000000
#define ZENOS_SYSCALL_HALT 50
#define ZENOS_SYSCALL_FORK 51
#define ZENOS_SYSCALL_PIPE 52
#define ZENOS_SYSCALL_DUP 53
#define ZENOS_SYSCALL_DUP2 54
#define ZENOS_SYSCALL_OPENDIR 55
#define ZENOS_SYSCALL_READDIR 56
#define ZENOS_SYSCALL_CLOSEDIR 57
#define ZENOS_SYSCALL_SIGACTION 58
#define ZENOS_SYSCALL_SIGRETURN 59
#define ZENOS_SYSCALL_SIGPROCMASK 60
#define ZENOS_SYSCALL_SOCKET 61
#define ZENOS_SYSCALL_CONNECT 62
#define ZENOS_SYSCALL_SEND 63
#define ZENOS_SYSCALL_RECV 64
#define ZENOS_SYSCALL_CLOSESOCKET 65
#define ZENOS_SYSCALL_GETSOCKOPT 109
#define ZENOS_SYSCALL_SOCK_SHUTDOWN 110
#define ZENOS_SYSCALL_CLONE_THREAD 111
#define ZENOS_SYSCALL_THREAD_EXIT 112
#define ZENOS_SYSCALL_GETTID 113
#define ZENOS_SYSCALL_FDFLAGS 118
#define ZENOS_SYSCALL_SIGALTSTACK 119
#define ZENOS_SYSCALL_GETRLIMIT 120
#define ZENOS_SYSCALL_UTIME 121
#define ZENOS_SYSCALL_UMASK 122
#define ZENOS_SYSCALL_SIGPENDING 123
#define ZENOS_SYSCALL_MMAP_FD 124
#define ZENOS_SYSCALL_UNIX_SENDMSG 125
#define ZENOS_SYSCALL_UNIX_RECVMSG 126
#define ZENOS_SYSCALL_MEMFD_CREATE 127
#define ZENOS_SYSCALL_EVENTFD 128
#define ZENOS_SYSCALL_EPOLL_CREATE 129
#define ZENOS_SYSCALL_EPOLL_CTL 130
#define ZENOS_SYSCALL_EPOLL_WAIT 131
#define ZENOS_SYSCALL_MADVISE 132
#define ZENOS_SYSCALL_MREMAP 133
#define ZENOS_SYSCALL_READLINK 134
#define ZENOS_SYSCALL_LSTAT 135
#define ZENOS_SYSCALL_TGKILL 114
#define ZENOS_SYSCALL_SIGSUSPEND 137
#define ZENOS_SYSCALL_SIGTIMEDWAIT 144
#define ZENOS_SYSCALL_GETHOSTBYNAME 66
#define ZENOS_SYSCALL_FUTEX 67
#define ZENOS_SYSCALL_IOCTL 69
#define ZENOS_SYSCALL_ARCH_PRCTL 74
#define ZENOS_SYSCALL_MPROTECT 75
#define ZENOS_SYSCALL_UNIX_SOCKET    76
#define ZENOS_SYSCALL_UNIX_BIND      77
#define ZENOS_SYSCALL_UNIX_LISTEN    78
#define ZENOS_SYSCALL_UNIX_ACCEPT    79
#define ZENOS_SYSCALL_UNIX_CONNECT   80
#define ZENOS_SYSCALL_UNIX_SEND      81
#define ZENOS_SYSCALL_UNIX_RECV      82
#define ZENOS_SYSCALL_UNIX_SHUTDOWN  83
#define ZENOS_SYSCALL_GETSOCKNAME    84
#define ZENOS_SYSCALL_GETPEERNAME    86
#define ZENOS_SYSCALL_UNIX_SOCKETPAIR 87
#define ZENOS_SYSCALL_RENAME 88
#define ZENOS_SYSCALL_FTRUNCATE 89
#define ZENOS_SYSCALL_FSYNC 90
#define ZENOS_SYSCALL_SETITIMER 200
#define ZENOS_SYSCALL_SYMLINK 201
#define ZENOS_SYSCALL_LINK 202
#define ZENOS_SYSCALL_CHMOD 203
#define ZENOS_SYSCALL_CHOWN 204
#define ZENOS_SYSCALL_SETRESUID 205
#define ZENOS_SYSCALL_SETRESGID 206
#define ZENOS_SYSCALL_GETRESUID 207
#define ZENOS_SYSCALL_GETRESGID 208
#define ZENOS_SYSCALL_SETGROUPS 209
#define ZENOS_SYSCALL_GETGROUPS 210
#define ZENOS_SYSCALL_ACCESS 211
#define ZENOS_SYSCALL_STATFS 91
#define ZENOS_SYSCALL_FSTATFS 92
#define ZENOS_SYSCALL_PRCTL 93
#define ZENOS_SYSCALL_SYSINFO 94
#define ZENOS_SYSCALL_SCHED_GETAFFINITY 95
#define ZENOS_SYSCALL_SCHED_SETAFFINITY 96
#define ZENOS_SYSCALL_GETUID 97
#define ZENOS_SYSCALL_GETGID 98
#define ZENOS_SYSCALL_GETEUID 99
#define ZENOS_SYSCALL_GETEGID 100
#define ZENOS_SYSCALL_GETPPID 101
#define ZENOS_SYSCALL_POLL 102
#define ZENOS_SYSCALL_SETPGID 104
#define ZENOS_SYSCALL_GETPGID 105
#define ZENOS_SYSCALL_GETSID 106
#define ZENOS_SYSCALL_SETSID 107

#define ZENOS_FUTEX_WAIT 0
#define ZENOS_FUTEX_WAKE 1

#define ARCH_SET_GS 0x1001
#define ARCH_SET_FS 0x1002
#define ARCH_GET_FS 0x1003
#define ARCH_GET_GS 0x1004

struct zenos_stat {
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
	uint64_t atime_sec;
	uint64_t mtime_sec;
	uint64_t ctime_sec;
};

struct zenos_dirent {
	uint64_t d_ino;
	uint8_t d_type;
	char d_name[256];
};

struct zenos_sigaction {
	uint64_t handler;
	uint64_t flags;
	uint64_t mask;
};

struct zenos_unix_msg {
	unsigned long iov;
	unsigned long iovlen;
	unsigned long fds;
	unsigned int nfds;
	int flags;
	unsigned long name;
	unsigned int namelen;
	unsigned int pad;
};

struct zenos_mmap_fd_args {
	unsigned long addr;
	unsigned long length;
	int prot;
	int flags;
	int fd;
	int pad;
	unsigned long offset;
};

struct zenos_statfs {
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
};

struct zenos_sysinfo {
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
};

#define ZENOS_SYSCALL_FCHDIR 145
#define ZENOS_SYSCALL_FLOCK 146
#define ZENOS_SYSCALL_FCNTL_LOCK 147
#define ZENOS_SYSCALL_SENDFILE 148
#define ZENOS_SYSCALL_INOTIFY_INIT 149
#define ZENOS_SYSCALL_INOTIFY_ADD 150
#define ZENOS_SYSCALL_INOTIFY_RM 151

static inline long zenos_do_syscall0(long num) {
	long ret;
	asm volatile("syscall"
		: "=a"(ret)
		: "a"(num)
		: "rcx", "r11", "rdi", "rsi", "rdx", "r10", "r8", "r9", "cc", "memory");
	return ret;
}

static inline long zenos_do_syscall1(long num, long a1) {
	long ret;
	register long rdi asm("rdi") = a1;
	asm volatile("syscall"
		: "=a"(ret), "+D"(rdi)
		: "a"(num)
		: "rcx", "r11", "rsi", "rdx", "r10", "r8", "r9", "cc", "memory");
	return ret;
}

static inline long zenos_do_syscall2(long num, long a1, long a2) {
	long ret;
	register long rdi asm("rdi") = a1;
	register long rsi asm("rsi") = a2;
	asm volatile("syscall"
		: "=a"(ret), "+D"(rdi), "+S"(rsi)
		: "a"(num)
		: "rcx", "r11", "rdx", "r10", "r8", "r9", "cc", "memory");
	return ret;
}

static inline long zenos_do_syscall3(long num, long a1, long a2, long a3) {
	long ret;
	register long rdi asm("rdi") = a1;
	register long rsi asm("rsi") = a2;
	register long rdx asm("rdx") = a3;
	asm volatile("syscall"
		: "=a"(ret), "+D"(rdi), "+S"(rsi), "+d"(rdx)
		: "a"(num)
		: "rcx", "r11", "r10", "r8", "r9", "cc", "memory");
	return ret;
}

static inline long zenos_do_syscall4(long num, long a1, long a2, long a3, long a4) {
	long ret;
	register long rdi asm("rdi") = a1;
	register long rsi asm("rsi") = a2;
	register long rdx asm("rdx") = a3;
	register long r10 asm("r10") = a4;
	asm volatile("syscall"
		: "=a"(ret), "+D"(rdi), "+S"(rsi), "+d"(rdx), "+r"(r10)
		: "a"(num)
		: "rcx", "r11", "r8", "r9", "cc", "memory");
	return ret;
}

static inline long zenos_do_syscall5(long num, long a1, long a2, long a3, long a4, long a5) {
	long ret;
	register long rdi asm("rdi") = a1;
	register long rsi asm("rsi") = a2;
	register long rdx asm("rdx") = a3;
	register long r10 asm("r10") = a4;
	register long r8 asm("r8") = a5;
	asm volatile("syscall"
		: "=a"(ret), "+D"(rdi), "+S"(rsi), "+d"(rdx), "+r"(r10), "+r"(r8)
		: "a"(num)
		: "rcx", "r11", "r9", "cc", "memory");
	return ret;
}

#endif
