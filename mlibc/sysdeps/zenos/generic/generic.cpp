#include <sys/time.h>
#include <asm/ioctls.h>
#include <bits/ensure.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <termios.h>
#include <unistd.h>
#include <netinet/in.h>

#include <frg/manual_box.hpp>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/debug.hpp>
#include <mlibc/tcb.hpp>
#include <mlibc/thread.hpp>
#include <mlibc/fsfd_target.hpp>

#include "syscall.h"

namespace {

static bool inet_sockets[64];
static bool inet_nonblock[64];

static bool is_inet_socket(int fd) {
	return fd >= 0 && static_cast<size_t>(fd) < (sizeof(inet_sockets) / sizeof(inet_sockets[0])) && inet_sockets[fd];
}

static void set_inet_socket(int fd, bool value) {
	if(fd >= 0 && static_cast<size_t>(fd) < (sizeof(inet_sockets) / sizeof(inet_sockets[0])))
		inet_sockets[fd] = value;
}

static int sc_error(long ret) {
	return ret < 0 ? static_cast<int>(-ret) : 0;
}

static int finish_fd(long ret, int *fd) {
	int e = sc_error(ret);
	if(e)
		return e;
	*fd = static_cast<int>(ret);
	return 0;
}

static constexpr int FD_PATH_MAX_FDS = 256;
static constexpr size_t FD_PATH_LEN = 256;
static char fd_paths[FD_PATH_MAX_FDS][FD_PATH_LEN];

static bool fd_path_valid(int fd) {
	return fd >= 0 && fd < FD_PATH_MAX_FDS;
}

static void fd_path_clear(int fd) {
	if(fd_path_valid(fd))
		fd_paths[fd][0] = '\0';
}

static void fd_path_copy(int from, int to) {
	if(!fd_path_valid(from) || !fd_path_valid(to))
		return;
	memcpy(fd_paths[to], fd_paths[from], FD_PATH_LEN);
}

static void fd_path_record(int fd, const char *path) {
	if(!fd_path_valid(fd) || !path)
		return;
	char *dst = fd_paths[fd];
	size_t plen = strlen(path);
	if(path[0] == '/') {
		if(plen >= FD_PATH_LEN) {
			dst[0] = '\0';
			return;
		}
		memcpy(dst, path, plen + 1);
		return;
	}
	char cwd[FD_PATH_LEN];
	long r = zenos_do_syscall2(ZENOS_SYSCALL_GETCWD, reinterpret_cast<long>(cwd), sizeof(cwd));
	if(r < 0) {
		dst[0] = '\0';
		return;
	}
	cwd[sizeof(cwd) - 1] = '\0';
	size_t clen = strlen(cwd);
	bool slash = clen > 0 && cwd[clen - 1] == '/';
	if(clen + (slash ? 0 : 1) + plen >= FD_PATH_LEN) {
		dst[0] = '\0';
		return;
	}
	memcpy(dst, cwd, clen);
	size_t pos = clen;
	if(!slash)
		dst[pos++] = '/';
	memcpy(dst + pos, path, plen + 1);
}

static int resolve_at(int dirfd, const char *path, char *out, size_t out_size, const char **res) {
	if(!path)
		return EFAULT;
	if(dirfd == AT_FDCWD || path[0] == '/') {
		*res = path;
		return 0;
	}
	if(!fd_path_valid(dirfd))
		return EBADF;
	const char *dir = fd_paths[dirfd];
	size_t dlen = strlen(dir);
	if(!dlen)
		return ENOTDIR;
	size_t plen = strlen(path);
	bool slash = dir[dlen - 1] == '/';
	if(dlen + (slash ? 0 : 1) + plen >= out_size)
		return ENAMETOOLONG;
	memcpy(out, dir, dlen);
	size_t pos = dlen;
	if(!slash)
		out[pos++] = '/';
	memcpy(out + pos, path, plen + 1);
	*res = out;
	return 0;
}

static int set_cloexec(int fd, bool on) {
	return sc_error(zenos_do_syscall3(ZENOS_SYSCALL_FDFLAGS, fd, 1, on ? 1 : 0));
}

static int translate_status(long kernel_ret, int *status, pid_t *ret_pid) {
	int e = sc_error(kernel_ret);
	if(e)
		return e;
	if(ret_pid)
		*ret_pid = static_cast<pid_t>(kernel_ret);
	if(status && kernel_ret > 0)
		*status &= 0xffff;
	return 0;
}

static void translate_stat(const zenos_stat &in, struct stat *out) {
	memset(out, 0, sizeof(*out));
	out->st_dev = in.st_dev;
	out->st_ino = in.st_ino;
	out->st_mode = in.st_mode;
	out->st_nlink = in.st_nlink;
	out->st_uid = in.st_uid;
	out->st_gid = in.st_gid;
	out->st_rdev = in.st_rdev;
	out->st_size = in.st_size;
	out->st_blksize = in.st_blksize;
	out->st_blocks = in.st_blocks;
	out->st_atim.tv_sec = in.atime_sec;
	out->st_mtim.tv_sec = in.mtime_sec;
	out->st_ctim.tv_sec = in.ctime_sec;
}

static void translate_statvfs(const zenos_statfs &in, struct statvfs *out) {
	memset(out, 0, sizeof(*out));
	out->f_bsize = in.f_bsize;
	out->f_frsize = in.f_frsize ? in.f_frsize : in.f_bsize;
	out->f_blocks = in.f_blocks;
	out->f_bfree = in.f_bfree;
	out->f_bavail = in.f_bavail;
	out->f_files = in.f_files;
	out->f_ffree = in.f_ffree;
	out->f_favail = in.f_ffree;
	out->f_fsid = in.f_fsid;
	out->f_flag = in.f_flags;
	out->f_namemax = in.f_namelen;
}

static int compute_argc(char *const argv[]) {
	if(!argv)
		return 0;
	int argc = 0;
	while(argv[argc])
		argc++;
	return argc;
}

static size_t bounded_length(const char *s, size_t limit) {
	size_t n = 0;
	while(n < limit && s[n])
		n++;
	return n;
}

}

namespace mlibc {

void Sysdeps<LibcLog>::operator()(const char *message) {
	zenos_do_syscall3(ZENOS_SYSCALL_LOG, reinterpret_cast<long>(message), 1, 0);
}

[[noreturn]] void Sysdeps<LibcPanic>::operator()() {
	sysdep<LibcLog>("mlibc panic");
	sysdep<Exit>(1);
}

[[noreturn]] void Sysdeps<Exit>::operator()(int status) {
	zenos_do_syscall1(ZENOS_SYSCALL_EXIT, status);
	__builtin_unreachable();
}

int Sysdeps<TcbSet>::operator()(void *pointer) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_ARCH_PRCTL,
			ARCH_SET_FS, reinterpret_cast<long>(pointer));
	return sc_error(ret);
}

int Sysdeps<ThreadSetname>::operator()(void *tcb, const char *name) {
	if(reinterpret_cast<Tcb *>(tcb) != get_current_tcb())
		return ENOSYS;
	if(strlen(name) > 15)
		return ERANGE;
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_PRCTL, 15, reinterpret_cast<long>(name));
	return sc_error(ret);
}

int Sysdeps<ThreadGetname>::operator()(void *tcb, char *name, size_t size) {
	if(reinterpret_cast<Tcb *>(tcb) != get_current_tcb())
		return ENOSYS;
	if(size < 16)
		return ERANGE;
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_PRCTL, 16, reinterpret_cast<long>(name));
	return sc_error(ret);
}

int Sysdeps<GetEntropy>::operator()(void *buffer, size_t length) {
	int fd;
	if(int e = sysdep<Open>("/dev/urandom", O_RDONLY, 0, &fd))
		return e;
	auto *p = static_cast<char *>(buffer);
	size_t done = 0;
	int err = 0;
	while(done < length) {
		ssize_t n;
		if(int e = sysdep<Read>(fd, p + done, length - done, &n)) {
			err = e;
			break;
		}
		if(n <= 0) {
			err = EIO;
			break;
		}
		done += n;
	}
	sysdep<Close>(fd);
	return err;
}

int Sysdeps<GetLoadavg>::operator()(double *samples) {
	zenos_sysinfo zi{};
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_SYSINFO, reinterpret_cast<long>(&zi));
	if(int e = sc_error(ret))
		return e;
	for(int i = 0; i < 3; i++)
		samples[i] = static_cast<double>(zi.loads[i]) / 65536.0;
	return 0;
}

int Sysdeps<FutexWait>::operator()(int *pointer, int expected, const struct timespec *time) {
	long ret = zenos_do_syscall4(ZENOS_SYSCALL_FUTEX,
			reinterpret_cast<long>(pointer), ZENOS_FUTEX_WAIT, expected,
			reinterpret_cast<long>(time));
	return sc_error(ret);
}

int Sysdeps<FutexWake>::operator()(int *pointer, bool all) {
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_FUTEX,
			reinterpret_cast<long>(pointer), ZENOS_FUTEX_WAKE, all ? 0x7fffffff : 1);
	return sc_error(ret);
}

int Sysdeps<VmMap>::operator()(void *hint, size_t size, int prot, int flags, int fd, off_t offset, void **window) {
	if(fd == -1) {
		if(offset)
			return EINVAL;
		long ret = zenos_do_syscall4(ZENOS_SYSCALL_MMAP, reinterpret_cast<long>(hint),
				size, prot, flags);
		int e = sc_error(ret);
		if(e)
			return e;
		*window = reinterpret_cast<void *>(ret);
		return 0;
	}

	if(fd >= 0) {
		zenos_mmap_fd_args args = {
			reinterpret_cast<unsigned long>(hint), size, prot, flags, fd, 0,
			static_cast<unsigned long>(offset)
		};
		long ret = zenos_do_syscall1(ZENOS_SYSCALL_MMAP_FD, reinterpret_cast<long>(&args));
		int e = sc_error(ret);
		if(!e) {
			*window = reinterpret_cast<void *>(ret);
			return 0;
		}
		if(e != ENODEV)
			return e;
	}

	if((flags & MAP_SHARED) && (prot & PROT_WRITE))
		return ENOTSUP;

	int anon_flags = (flags & ~MAP_SHARED) | MAP_PRIVATE | MAP_ANONYMOUS;
	long ret = zenos_do_syscall4(ZENOS_SYSCALL_MMAP, reinterpret_cast<long>(hint),
			size, PROT_READ | PROT_WRITE, anon_flags);
	int e = sc_error(ret);
	if(e)
		return e;
	auto base = reinterpret_cast<char *>(ret);

	size_t done = 0;
	while(done < size) {
		ssize_t got = 0;
		e = sysdep<Pread>(fd, base + done, size - done, offset + done, &got);
		if(e) {
			sysdep<VmUnmap>(base, size);
			return e;
		}
		if(got <= 0)
			break;
		done += got;
	}

	if(prot != (PROT_READ | PROT_WRITE)) {
		e = sysdep<VmProtect>(base, size, prot);
		if(e) {
			sysdep<VmUnmap>(base, size);
			return e;
		}
	}
	*window = base;
	return 0;
}

int Sysdeps<VmUnmap>::operator()(void *pointer, size_t size) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_MUNMAP, reinterpret_cast<long>(pointer), size);
	return sc_error(ret);
}

int Sysdeps<AnonAllocate>::operator()(size_t size, void **pointer) {
	return sysdep<VmMap>(nullptr, size, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0, pointer);
}

int Sysdeps<AnonFree>::operator()(void *pointer, size_t size) {
	return sysdep<VmUnmap>(pointer, size);
}

int Sysdeps<VmProtect>::operator()(void *pointer, size_t size, int prot) {
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_MPROTECT,
			reinterpret_cast<long>(pointer), size, prot);
	return sc_error(ret);
}

int Sysdeps<Openat>::operator()(int dirfd, const char *path, int flags, mode_t mode, int *fd) {
	char rbuf[FD_PATH_LEN];
	const char *rp;
	int re = resolve_at(dirfd, path, rbuf, sizeof(rbuf), &rp);
	if(re)
		return re;
	struct stat before{};
	bool fresh = (flags & O_CREAT) && sysdep<Stat>(fsfd_target::path, -1, rp, 0, &before) == ENOENT;
	int e = finish_fd(zenos_do_syscall2(ZENOS_SYSCALL_OPEN,
			reinterpret_cast<long>(rp), flags), fd);
	if(e)
		return e;
	fd_path_record(*fd, rp);
	if(fresh)
		sysdep<Chmod>(rp, mode & 0755);
	if(flags & O_CLOEXEC)
		set_cloexec(*fd, true);
	return 0;
}

int Sysdeps<Open>::operator()(const char *path, int flags, mode_t mode, int *fd) {
	return sysdep<Openat>(AT_FDCWD, path, flags, mode, fd);
}

int Sysdeps<OpenDir>::operator()(const char *path, int *handle) {
	int e = finish_fd(zenos_do_syscall1(ZENOS_SYSCALL_OPENDIR,
			reinterpret_cast<long>(path)), handle);
	if(!e)
		fd_path_record(*handle, path);
	return e;
}

int Sysdeps<ReadEntries>::operator()(int handle, void *buffer, size_t max_size, size_t *bytes_read) {
	size_t written = 0;

	while(written + offsetof(struct dirent, d_name) + 2 <= max_size) {
		zenos_dirent dent{};
		long ret = zenos_do_syscall2(ZENOS_SYSCALL_READDIR, handle, reinterpret_cast<long>(&dent));
		int e = sc_error(ret);
		if(e)
			return e;
		if(ret <= 0)
			break;

		auto ent = reinterpret_cast<struct dirent *>(reinterpret_cast<char *>(buffer) + written);
		size_t name_len = bounded_length(dent.d_name, sizeof(dent.d_name));
		size_t reclen = offsetof(struct dirent, d_name) + name_len + 1;
		reclen = (reclen + alignof(struct dirent) - 1) & ~(alignof(struct dirent) - 1);
		if(written + reclen > max_size)
			break;

		memset(ent, 0, reclen);
		ent->d_ino = dent.d_ino;
		ent->d_off = 0;
		ent->d_reclen = reclen;
		ent->d_type = dent.d_type;
		memcpy(ent->d_name, dent.d_name, name_len);
		ent->d_name[name_len] = '\0';
		written += reclen;
	}

	*bytes_read = written;
	return 0;
}

int Sysdeps<Read>::operator()(int fd, void *buf, size_t count, ssize_t *bytes_read) {
	if(is_inet_socket(fd)) {
		long ret = zenos_do_syscall4(ZENOS_SYSCALL_RECV, fd, reinterpret_cast<long>(buf), count, 0);
		int e = sc_error(ret);
		if(e)
			return e;
		*bytes_read = ret;
		return 0;
	}
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_READ, fd, reinterpret_cast<long>(buf), count);
	int e = sc_error(ret);
	if(e)
		return e;
	*bytes_read = ret;
	return 0;
}

int Sysdeps<Write>::operator()(int fd, const void *buf, size_t count, ssize_t *bytes_written) {
	if(is_inet_socket(fd)) {
		long ret = zenos_do_syscall4(ZENOS_SYSCALL_SEND, fd, reinterpret_cast<long>(buf), count, 0);
		int e = sc_error(ret);
		if(e)
			return e;
		if(bytes_written)
			*bytes_written = ret;
		return 0;
	}
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_WRITE, fd, reinterpret_cast<long>(buf), count);
	int e = sc_error(ret);
	if(e)
		return e;
	if(bytes_written)
		*bytes_written = ret;
	return 0;
}

int Sysdeps<Seek>::operator()(int fd, off_t offset, int whence, off_t *new_offset) {
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_LSEEK, fd, offset, whence);
	int e = sc_error(ret);
	if(e)
		return e;
	*new_offset = ret;
	return 0;
}

int Sysdeps<Close>::operator()(int fd) {
	fd_path_clear(fd);
	if(is_inet_socket(fd)) {
		long ret = zenos_do_syscall1(ZENOS_SYSCALL_CLOSESOCKET, fd);
		set_inet_socket(fd, false);
		if(fd >= 0 && static_cast<size_t>(fd) < sizeof(inet_nonblock))
			inet_nonblock[fd] = false;
		return sc_error(ret);
	}
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_CLOSE, fd);
	return sc_error(ret);
}

int Sysdeps<ClockGet>::operator()(int clock, time_t *secs, long *nanos) {
	struct timespec ts{};
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_CLOCK_GETTIME, clock, reinterpret_cast<long>(&ts));
	int e = sc_error(ret);
	if(e)
		return e;
	*secs = ts.tv_sec;
	*nanos = ts.tv_nsec;
	return 0;
}

int Sysdeps<ClockGetres>::operator()(int clock, time_t *secs, long *nanos) {
	(void)clock;
	*secs = 0;
	*nanos = 1;
	return 0;
}

int Sysdeps<Sleep>::operator()(time_t *secs, long *nanos) {
	struct timespec req{};
	req.tv_sec = *secs;
	req.tv_nsec = *nanos;
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_NANOSLEEP, reinterpret_cast<long>(&req));
	int e = sc_error(ret);
	if(e)
		return e;
	*secs = 0;
	*nanos = 0;
	return 0;
}

int Sysdeps<Isatty>::operator()(int fd) {
	struct winsize ws{};
	int ignored = 0;
	if(!sysdep<Ioctl>(fd, TIOCGWINSZ, &ws, &ignored))
		return 0;
	return ENOTTY;
}

int Sysdeps<Ttyname>::operator()(int fd, char *buf, size_t size) {
	static constexpr const char path[] = "/dev/tty";
	if(size < sizeof(path))
		return ERANGE;
	if(int e = sysdep<Isatty>(fd); e)
		return e;
	memcpy(buf, path, sizeof(path));
	return 0;
}

int Sysdeps<GetCwd>::operator()(char *buffer, size_t size) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_GETCWD, reinterpret_cast<long>(buffer), size);
	return sc_error(ret);
}

int Sysdeps<Chdir>::operator()(const char *path) {
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_CHDIR, reinterpret_cast<long>(path));
	return sc_error(ret);
}

int Sysdeps<Mkdir>::operator()(const char *path, mode_t mode) {
	(void)mode;
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_MKDIR, reinterpret_cast<long>(path));
	return sc_error(ret);
}

int Sysdeps<Rmdir>::operator()(const char *path) {
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_RMDIR, reinterpret_cast<long>(path));
	return sc_error(ret);
}

int Sysdeps<Unlinkat>::operator()(int dirfd, const char *path, int flags) {
	char rbuf[FD_PATH_LEN];
	const char *rp;
	int re = resolve_at(dirfd, path, rbuf, sizeof(rbuf), &rp);
	if(re)
		return re;
	long ret = flags & AT_REMOVEDIR
		? zenos_do_syscall1(ZENOS_SYSCALL_RMDIR, reinterpret_cast<long>(rp))
		: zenos_do_syscall1(ZENOS_SYSCALL_DELETE, reinterpret_cast<long>(rp));
	return sc_error(ret);
}

int Sysdeps<Rename>::operator()(const char *path, const char *new_path) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_RENAME,
			reinterpret_cast<long>(path), reinterpret_cast<long>(new_path));
	return sc_error(ret);
}

int Sysdeps<Renameat>::operator()(int olddirfd, const char *old_path, int newdirfd, const char *new_path) {
	char obuf[FD_PATH_LEN];
	char nbuf[FD_PATH_LEN];
	const char *op;
	const char *np;
	int re = resolve_at(olddirfd, old_path, obuf, sizeof(obuf), &op);
	if(re)
		return re;
	re = resolve_at(newdirfd, new_path, nbuf, sizeof(nbuf), &np);
	if(re)
		return re;
	return sysdep<Rename>(op, np);
}

int Sysdeps<Access>::operator()(const char *path, int mode) {
	return sc_error(zenos_do_syscall2(ZENOS_SYSCALL_ACCESS, (long)path, mode));
}

int Sysdeps<Faccessat>::operator()(int dirfd, const char *pathname, int mode, int flags) {
	(void)flags;
	char rbuf[FD_PATH_LEN];
	const char *rp;
	int re = resolve_at(dirfd, pathname, rbuf, sizeof(rbuf), &rp);
	if(re)
		return re;
	return sysdep<Access>(rp, mode);
}

int Sysdeps<Stat>::operator()(fsfd_target fsfdt, int fd, const char *path, int flags, struct stat *statbuf) {
	zenos_stat zst{};
	long ret = -1;
	long stat_nr = (flags & AT_SYMLINK_NOFOLLOW) ? ZENOS_SYSCALL_LSTAT : ZENOS_SYSCALL_STAT;

	switch(fsfdt) {
		case fsfd_target::path:
			ret = zenos_do_syscall2(stat_nr, reinterpret_cast<long>(path), reinterpret_cast<long>(&zst));
			break;
		case fsfd_target::fd:
			ret = zenos_do_syscall2(ZENOS_SYSCALL_FSTAT, fd, reinterpret_cast<long>(&zst));
			break;
		case fsfd_target::fd_path: {
			if(path && !path[0]) {
				ret = zenos_do_syscall2(ZENOS_SYSCALL_FSTAT, fd, reinterpret_cast<long>(&zst));
				break;
			}
			char rbuf[FD_PATH_LEN];
			const char *rp;
			int re = resolve_at(fd, path, rbuf, sizeof(rbuf), &rp);
			if(re)
				return re;
			ret = zenos_do_syscall2(stat_nr, reinterpret_cast<long>(rp), reinterpret_cast<long>(&zst));
			break;
		}
		default:
			return ENOSYS;
	}

	int e = sc_error(ret);
	if(e)
		return e;
	translate_stat(zst, statbuf);
	return 0;
}

int Sysdeps<Statvfs>::operator()(const char *path, struct statvfs *out) {
	zenos_statfs zst{};
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_STATFS,
			reinterpret_cast<long>(path), reinterpret_cast<long>(&zst));
	int e = sc_error(ret);
	if(e)
		return e;
	translate_statvfs(zst, out);
	return 0;
}

int Sysdeps<Fstatvfs>::operator()(int fd, struct statvfs *out) {
	zenos_statfs zst{};
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_FSTATFS,
			fd, reinterpret_cast<long>(&zst));
	int e = sc_error(ret);
	if(e)
		return e;
	translate_statvfs(zst, out);
	return 0;
}

int Sysdeps<Dup>::operator()(int fd, int flags, int *newfd) {
	int e = finish_fd(zenos_do_syscall2(ZENOS_SYSCALL_DUP, fd, 0), newfd);
	if(e)
		return e;
	fd_path_copy(fd, *newfd);
	if(flags & O_CLOEXEC)
		set_cloexec(*newfd, true);
	return 0;
}

int Sysdeps<Dup2>::operator()(int fd, int flags, int newfd) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_DUP2, fd, newfd);
	int e = sc_error(ret);
	if(e)
		return e;
	fd_path_copy(fd, newfd);
	if(flags & O_CLOEXEC)
		set_cloexec(newfd, true);
	return 0;
}

int Sysdeps<Fcntl>::operator()(int fd, int request, va_list args, int *result) {
	switch(request) {
		case F_GETFD: {
			long r = zenos_do_syscall3(ZENOS_SYSCALL_FDFLAGS, fd, 0, 0);
			int er = sc_error(r);
			if(er)
				return er;
			*result = r ? FD_CLOEXEC : 0;
			return 0;
		}
		case F_SETFD: {
			int v = va_arg(args, int);
			int er = set_cloexec(fd, (v & FD_CLOEXEC) != 0);
			if(er)
				return er;
			*result = 0;
			return 0;
		}
		case F_GETFL: {
			if(is_inet_socket(fd)) {
				*result = O_RDWR | (inet_nonblock[fd] ? O_NONBLOCK : 0);
				return 0;
			}
			long r = zenos_do_syscall3(ZENOS_SYSCALL_FDFLAGS, fd, 2, 0);
			int er = sc_error(r);
			if(er)
				return er;
			*result = r;
			return 0;
		}
		case F_SETFL: {
			int fl = va_arg(args, int);
			if(is_inet_socket(fd)) {
				int on = (fl & O_NONBLOCK) != 0;
				long r = zenos_do_syscall3(ZENOS_SYSCALL_IOCTL, fd, 0x5421, reinterpret_cast<long>(&on));
				int er = sc_error(r);
				if(er)
					return er;
				inet_nonblock[fd] = on;
			} else {
				int er = sc_error(zenos_do_syscall3(ZENOS_SYSCALL_FDFLAGS, fd, 3, fl));
				if(er)
					return er;
			}
			*result = 0;
			return 0;
		}
		case F_DUPFD:
		case F_DUPFD_CLOEXEC: {
			int minfd = va_arg(args, int);
			int er = finish_fd(zenos_do_syscall2(ZENOS_SYSCALL_DUP, fd, minfd), result);
			if(er)
				return er;
			fd_path_copy(fd, *result);
			if(request == F_DUPFD_CLOEXEC)
				set_cloexec(*result, true);
			return 0;
		}
		case F_GETLK:
		case F_SETLK:
		case F_SETLKW: {
			struct flock *fl = va_arg(args, struct flock *);
			int cmd = request == F_GETLK ? 0 : (request == F_SETLK ? 1 : 2);
			int er = sc_error(zenos_do_syscall3(ZENOS_SYSCALL_FCNTL_LOCK, fd, cmd,
					reinterpret_cast<long>(fl)));
			if(er)
				return er;
			*result = 0;
			return 0;
		}
		default:
			return EINVAL;
	}
}

int Sysdeps<Fchdir>::operator()(int fd) {
	return sc_error(zenos_do_syscall1(ZENOS_SYSCALL_FCHDIR, fd));
}

int Sysdeps<Flock>::operator()(int fd, int options) {
	return sc_error(zenos_do_syscall2(ZENOS_SYSCALL_FLOCK, fd, options));
}

int Sysdeps<Poll>::operator()(struct pollfd *fds, nfds_t count, int timeout, int *num_events) {
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_POLL,
			reinterpret_cast<long>(fds), count, timeout);
	if(int e = sc_error(ret))
		return e;
	*num_events = static_cast<int>(ret);
	return 0;
}

static inline __fd_mask *zfd_bits(fd_set *set) {
	return reinterpret_cast<__fd_mask *>(set);
}

static inline bool zfd_isset(int fd, fd_set *set) {
	return (zfd_bits(set)[fd / __NFDBITS] >> (fd % __NFDBITS)) & 1;
}

static inline void zfd_set(int fd, fd_set *set) {
	zfd_bits(set)[fd / __NFDBITS] |= static_cast<__fd_mask>(1) << (fd % __NFDBITS);
}

static inline void zfd_zero(fd_set *set) {
	for(size_t i = 0; i < FD_SETSIZE / __NFDBITS; i++)
		zfd_bits(set)[i] = 0;
}

static inline bool zname_is_localhost(const char *name) {
	const char *lit = "localhost";
	while(*lit && *name == *lit) {
		name++;
		lit++;
	}
	return *name == 0 && *lit == 0;
}

int Sysdeps<Pselect>::operator()(int num_fds, fd_set *read_set, fd_set *write_set,
		fd_set *except_set, const struct timespec *timeout, const sigset_t *sigmask, int *num_events) {
	if(num_fds < 0 || num_fds > FD_SETSIZE)
		return EINVAL;

	struct pollfd pfds[FD_SETSIZE];
	nfds_t count = 0;
	for(int fd = 0; fd < num_fds; fd++) {
		short events = 0;
		if(read_set && zfd_isset(fd, read_set))
			events |= POLLIN;
		if(write_set && zfd_isset(fd, write_set))
			events |= POLLOUT;
		if(except_set && zfd_isset(fd, except_set))
			events |= POLLPRI;
		if(!events)
			continue;
		pfds[count].fd = fd;
		pfds[count].events = events;
		pfds[count].revents = 0;
		count++;
	}

	int ms = -1;
	if(timeout) {
		long long total = static_cast<long long>(timeout->tv_sec) * 1000
				+ (timeout->tv_nsec + 999999) / 1000000;
		ms = total > 0x7fffffff ? 0x7fffffff : static_cast<int>(total);
	}

	sigset_t saved{};
	if(sigmask) {
		if(int e = sysdep<Sigprocmask>(SIG_SETMASK, sigmask, &saved))
			return e;
	}

	int ready = 0;
	int e = sysdep<Poll>(pfds, count, ms, &ready);

	if(sigmask)
		sysdep<Sigprocmask>(SIG_SETMASK, &saved, nullptr);
	if(e)
		return e;

	if(read_set)
		zfd_zero(read_set);
	if(write_set)
		zfd_zero(write_set);
	if(except_set)
		zfd_zero(except_set);

	int total = 0;
	for(nfds_t i = 0; i < count; i++) {
		short re = pfds[i].revents;
		if(re & POLLNVAL)
			return EBADF;
		if(read_set && (pfds[i].events & POLLIN) && (re & (POLLIN | POLLHUP | POLLERR))) {
			zfd_set(pfds[i].fd, read_set);
			total++;
		}
		if(write_set && (pfds[i].events & POLLOUT) && (re & (POLLOUT | POLLERR))) {
			zfd_set(pfds[i].fd, write_set);
			total++;
		}
		if(except_set && (pfds[i].events & POLLPRI) && (re & POLLPRI)) {
			zfd_set(pfds[i].fd, except_set);
			total++;
		}
	}
	*num_events = total;
	return 0;
}

int Sysdeps<ResolveName>::operator()(const char *name, unsigned char *addr) {
	if(!name || !*name)
		return EINVAL;
	if(zname_is_localhost(name)) {
		addr[0] = 127;
		addr[1] = 0;
		addr[2] = 0;
		addr[3] = 1;
		return 0;
	}
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_GETHOSTBYNAME,
			reinterpret_cast<long>(name), reinterpret_cast<long>(addr));
	if(ret < 0)
		return ENOENT;
	return 0;
}

int Sysdeps<Readv>::operator()(int fd, const struct iovec *iovs, int iovc, ssize_t *bytes_read) {
	ssize_t total = 0;
	for(int i = 0; i < iovc; i++) {
		ssize_t chunk = 0;
		int e = sysdep<Read>(fd, iovs[i].iov_base, iovs[i].iov_len, &chunk);
		if(e)
			return e;
		total += chunk;
		if((size_t)chunk < iovs[i].iov_len)
			break;
	}
	*bytes_read = total;
	return 0;
}

int Sysdeps<Writev>::operator()(int fd, const struct iovec *iovs, int iovc, ssize_t *bytes_written) {
	ssize_t total = 0;
	for(int i = 0; i < iovc; i++) {
		ssize_t chunk = 0;
		int e = sysdep<Write>(fd, iovs[i].iov_base, iovs[i].iov_len, &chunk);
		if(e)
			return e;
		total += chunk;
		if((size_t)chunk < iovs[i].iov_len)
			break;
	}
	*bytes_written = total;
	return 0;
}

int Sysdeps<Pread>::operator()(int fd, void *buf, size_t n, off_t off, ssize_t *bytes_read) {
	off_t old_off = 0;
	int e = sysdep<Seek>(fd, 0, SEEK_CUR, &old_off);
	if(e)
		return e;
	off_t target = 0;
	e = sysdep<Seek>(fd, off, SEEK_SET, &target);
	if(e)
		return e;
	e = sysdep<Read>(fd, buf, n, bytes_read);
	off_t ignored = 0;
	sysdep<Seek>(fd, old_off, SEEK_SET, &ignored);
	return e;
}

int Sysdeps<Pwrite>::operator()(int fd, const void *buf, size_t n, off_t off, ssize_t *bytes_written) {
	off_t old_off = 0;
	int e = sysdep<Seek>(fd, 0, SEEK_CUR, &old_off);
	if(e)
		return e;
	off_t target = 0;
	e = sysdep<Seek>(fd, off, SEEK_SET, &target);
	if(e)
		return e;
	e = sysdep<Write>(fd, buf, n, bytes_written);
	off_t ignored = 0;
	sysdep<Seek>(fd, old_off, SEEK_SET, &ignored);
	return e;
}

int Sysdeps<Ioctl>::operator()(int fd, unsigned long request, void *arg, int *result) {
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_IOCTL, fd, request, reinterpret_cast<long>(arg));
	int e = sc_error(ret);
	if(e)
		return e;
	*result = ret;
	return 0;
}

int Sysdeps<Tcgetattr>::operator()(int fd, struct termios *attr) {
	int result = 0;
	int e = sysdep<Ioctl>(fd, TCGETS, attr, &result);
	if(e)
		return e;
	return 0;
}

int Sysdeps<Tcsetattr>::operator()(int fd, int optional_action, const struct termios *attr) {
	unsigned long req = TCSETS;
	switch(optional_action) {
		case TCSANOW:
			req = TCSETS;
			break;
		case TCSADRAIN:
			req = TCSETSW;
			break;
		case TCSAFLUSH:
			req = TCSETSF;
			break;
		default:
			return EINVAL;
	}
	int result = 0;
	return sysdep<Ioctl>(fd, req, const_cast<struct termios *>(attr), &result);
}

int Sysdeps<Tcdrain>::operator()(int fd) {
	return sysdep<Isatty>(fd);
}

int Sysdeps<Tcflow>::operator()(int fd, int action) {
	(void)action;
	return sysdep<Isatty>(fd);
}

int Sysdeps<Tcflush>::operator()(int fd, int queue) {
	(void)queue;
	return sysdep<Isatty>(fd);
}

int Sysdeps<Sigaltstack>::operator()(const stack_t *ss, stack_t *oss) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_SIGALTSTACK,
			reinterpret_cast<long>(ss), reinterpret_cast<long>(oss));
	return sc_error(ret);
}

int Sysdeps<GetCurrentStackInfo>::operator()(void **stack_base, size_t *stack_size) {
	constexpr uintptr_t base = 0x700000000000;
	constexpr uintptr_t top = base + 256 * 1024;
	constexpr uintptr_t low = base - 8 * 1024 * 1024 + 0x1000;
	*stack_base = reinterpret_cast<void *>(low);
	*stack_size = top - low;
	return 0;
}

int Sysdeps<GetRlimit>::operator()(int resource, struct rlimit *limit) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_GETRLIMIT, resource,
			reinterpret_cast<long>(limit));
	return sc_error(ret);
}

int Sysdeps<Sigaction>::operator()(int sig, const struct sigaction *act, struct sigaction *oldact) {
	zenos_sigaction kact{};
	zenos_sigaction kold{};
	if(act) {
		kact.handler = act->sa_flags & SA_SIGINFO
			? reinterpret_cast<uint64_t>(act->sa_sigaction)
			: reinterpret_cast<uint64_t>(act->sa_handler);
		kact.flags = act->sa_flags;
		kact.mask = act->sa_mask;
	}

	long ret = zenos_do_syscall3(ZENOS_SYSCALL_SIGACTION, sig,
			act ? reinterpret_cast<long>(&kact) : 0,
			oldact ? reinterpret_cast<long>(&kold) : 0);
	int e = sc_error(ret);
	if(e)
		return e;

	if(oldact) {
		memset(oldact, 0, sizeof(*oldact));
		oldact->sa_flags = kold.flags;
		oldact->sa_mask = kold.mask;
		if(kold.flags & SA_SIGINFO)
			oldact->sa_sigaction = reinterpret_cast<void (*)(int, siginfo_t *, void *)>(kold.handler);
		else
			oldact->sa_handler = reinterpret_cast<void (*)(int)>(kold.handler);
	}
	return 0;
}

int Sysdeps<Sigprocmask>::operator()(int how, const sigset_t *set, sigset_t *retrieve) {
	uint64_t new_mask = set ? static_cast<uint64_t>(*set) : 0;
	uint64_t old_mask = 0;
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_SIGPROCMASK, how,
			set ? reinterpret_cast<long>(&new_mask) : 0,
			retrieve ? reinterpret_cast<long>(&old_mask) : 0);
	int e = sc_error(ret);
	if(e)
		return e;
	if(retrieve)
		*retrieve = static_cast<sigset_t>(old_mask);
	return 0;
}

int Sysdeps<Sigsuspend>::operator()(const sigset_t *set) {
	uint64_t mask = static_cast<uint64_t>(*set);
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_SIGSUSPEND, reinterpret_cast<long>(&mask));
	return sc_error(ret);
}

int Sysdeps<Sigtimedwait>::operator()(const sigset_t *__restrict set, siginfo_t *__restrict info,
		const struct timespec *__restrict timeout, int *out_signal) {
	uint64_t mask = static_cast<uint64_t>(*set);
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_SIGTIMEDWAIT, reinterpret_cast<long>(&mask),
			reinterpret_cast<long>(timeout));
	int e = sc_error(ret);
	if(e)
		return e;
	if(info) {
		*info = siginfo_t{};
		info->si_signo = ret;
	}
	*out_signal = ret;
	return 0;
}

void Sysdeps<Yield>::operator()() {
	zenos_do_syscall0(ZENOS_SYSCALL_YIELD);
}

int Sysdeps<Pipe>::operator()(int *fds, int flags) {
	if(flags & ~(O_CLOEXEC | O_NONBLOCK))
		return EINVAL;
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_PIPE, reinterpret_cast<long>(fds));
	int e = sc_error(ret);
	if(e)
		return e;
	if(flags & O_NONBLOCK) {
		int on = 1;
		zenos_do_syscall3(ZENOS_SYSCALL_IOCTL, fds[0], 0x5421, reinterpret_cast<long>(&on));
		zenos_do_syscall3(ZENOS_SYSCALL_IOCTL, fds[1], 0x5421, reinterpret_cast<long>(&on));
	}
	if(flags & O_CLOEXEC) {
		set_cloexec(fds[0], true);
		set_cloexec(fds[1], true);
	}
	return 0;
}

int Sysdeps<MemfdCreate>::operator()(const char *name, int flags, int *fd) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_MEMFD_CREATE, reinterpret_cast<long>(name), flags);
	int e = sc_error(ret);
	if(e)
		return e;
	*fd = ret;
	return 0;
}

int Sysdeps<EventfdCreate>::operator()(unsigned int initval, int flags, int *fd) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_EVENTFD, initval, flags);
	int e = sc_error(ret);
	if(e)
		return e;
	*fd = ret;
	return 0;
}

int Sysdeps<EpollCreate>::operator()(int flags, int *fd) {
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_EPOLL_CREATE, flags);
	int e = sc_error(ret);
	if(e)
		return e;
	*fd = ret;
	return 0;
}

int Sysdeps<EpollCtl>::operator()(int epfd, int mode, int fd, struct epoll_event *ev) {
	long ret = zenos_do_syscall4(ZENOS_SYSCALL_EPOLL_CTL, epfd, mode, fd, reinterpret_cast<long>(ev));
	return sc_error(ret);
}

int Sysdeps<EpollPwait>::operator()(int epfd, struct epoll_event *ev, int n, int timeout, const sigset_t *sigmask, int *raised) {
	(void)sigmask;
	long ret = zenos_do_syscall4(ZENOS_SYSCALL_EPOLL_WAIT, epfd, reinterpret_cast<long>(ev), n, timeout);
	int e = sc_error(ret);
	if(e)
		return e;
	*raised = ret;
	return 0;
}

int Sysdeps<Madvise>::operator()(void *addr, size_t length, int advice) {
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_MADVISE, reinterpret_cast<long>(addr), length, advice);
	return sc_error(ret);
}

int Sysdeps<VmRemapFlags>::operator()(void *pointer, size_t size, size_t new_size, int flags, void *new_address, void **window) {
	long ret = zenos_do_syscall5(ZENOS_SYSCALL_MREMAP, reinterpret_cast<long>(pointer), size, new_size, flags, reinterpret_cast<long>(new_address));
	int e = sc_error(ret);
	if(e)
		return e;
	*window = reinterpret_cast<void *>(ret);
	return 0;
}

int Sysdeps<Fork>::operator()(pid_t *child) {
	long ret = zenos_do_syscall0(ZENOS_SYSCALL_FORK);
	int e = sc_error(ret);
	if(e)
		return e;
	*child = ret;
	return 0;
}

int Sysdeps<Execve>::operator()(const char *path, char *const argv[], char *const envp[]) {
	long ret = zenos_do_syscall4(ZENOS_SYSCALL_EXEC, reinterpret_cast<long>(path),
			compute_argc(argv), reinterpret_cast<long>(argv), reinterpret_cast<long>(envp));
	return sc_error(ret);
}

int Sysdeps<Waitid>::operator()(idtype_t idtype, id_t id, siginfo_t *info, int options) {
	if(!(options & (WEXITED | WSTOPPED | WCONTINUED))
			|| (options & ~(WNOHANG | WEXITED | WSTOPPED | WCONTINUED | WNOWAIT)))
		return EINVAL;
	long pid;
	if(idtype == P_ALL)
		pid = -1;
	else if(idtype == P_PID && id > 0)
		pid = id;
	else if(idtype == P_PGID)
		pid = -static_cast<long>(id);
	else
		return EINVAL;
	int flags = options & (WNOHANG | WSTOPPED | WNOWAIT);
	if(!(options & WEXITED))
		flags |= ZENOS_WAIT_NOEXIT;
	int status = 0;
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_WAIT_PID, pid, reinterpret_cast<long>(&status), flags);
	int e = sc_error(ret);
	if(e)
		return e;
	if(!info)
		return 0;
	memset(info, 0, sizeof(*info));
	if(ret == 0)
		return 0;
	info->si_signo = SIGCHLD;
	info->si_pid = ret;
	if((status & 0xff) == 0x7f) {
		info->si_code = CLD_STOPPED;
		info->si_status = (status >> 8) & 0xff;
	} else if(status & 0x7f) {
		info->si_code = CLD_KILLED;
		info->si_status = status & 0x7f;
	} else {
		info->si_code = CLD_EXITED;
		info->si_status = (status >> 8) & 0xff;
	}
	return 0;
}

int Sysdeps<Waitpid>::operator()(pid_t pid, int *status, int flags, struct rusage *ru, pid_t *ret_pid) {
	(void)ru;
	if(status)
		*status = 0;
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_WAIT_PID, pid, reinterpret_cast<long>(status), flags);
	return translate_status(ret, status, ret_pid);
}

pid_t Sysdeps<GetPid>::operator()() {
	return zenos_do_syscall0(ZENOS_SYSCALL_GETPID);
}

pid_t Sysdeps<GetPpid>::operator()() {
	return zenos_do_syscall0(ZENOS_SYSCALL_GETPPID);
}

int Sysdeps<GetPgid>::operator()(pid_t pid, pid_t *pgid) {
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_GETPGID, pid);
	int e = sc_error(ret);
	if(e)
		return e;
	*pgid = ret;
	return 0;
}

int Sysdeps<GetSid>::operator()(pid_t pid, pid_t *sid) {
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_GETSID, pid);
	int e = sc_error(ret);
	if(e)
		return e;
	*sid = ret;
	return 0;
}

int Sysdeps<SetPgid>::operator()(pid_t pid, pid_t pgid) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_SETPGID, pid, pgid);
	return sc_error(ret);
}

int Sysdeps<SetSid>::operator()(pid_t *sid) {
	long ret = zenos_do_syscall0(ZENOS_SYSCALL_SETSID);
	int e = sc_error(ret);
	if(e)
		return e;
	*sid = ret;
	return 0;
}

uid_t Sysdeps<GetUid>::operator()() {
	return zenos_do_syscall0(ZENOS_SYSCALL_GETUID);
}

gid_t Sysdeps<GetGid>::operator()() {
	return zenos_do_syscall0(ZENOS_SYSCALL_GETGID);
}

uid_t Sysdeps<GetEuid>::operator()() {
	return zenos_do_syscall0(ZENOS_SYSCALL_GETEUID);
}

gid_t Sysdeps<GetEgid>::operator()() {
	return zenos_do_syscall0(ZENOS_SYSCALL_GETEGID);
}

int Sysdeps<GetAffinity>::operator()(pid_t pid, size_t cpusetsize, cpu_set_t *mask) {
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_SCHED_GETAFFINITY,
			pid, cpusetsize, reinterpret_cast<long>(mask));
	return sc_error(ret);
}

int Sysdeps<InetConfigured>::operator()(bool *ipv4, bool *ipv6) {
	struct {
		uint32_t flags;
		int32_t percent;
		uint32_t reserved[2];
	} info{};
	long res = zenos_do_syscall1(116, reinterpret_cast<long>(&info));
	if(int e = sc_error(res); e)
		return e;
	*ipv4 = info.flags & 0x8;
	*ipv6 = false;
	return 0;
}

int Sysdeps<Sysconf>::operator()(int num, long *ret) {
	if(num == _SC_PHYS_PAGES || num == _SC_AVPHYS_PAGES) {
		zenos_sysinfo zi{};
		long res = zenos_do_syscall1(ZENOS_SYSCALL_SYSINFO, reinterpret_cast<long>(&zi));
		if(int e = sc_error(res); e)
			return e;
		unsigned long long bytes = num == _SC_PHYS_PAGES ? zi.totalram : zi.freeram;
		*ret = bytes * zi.mem_unit / 4096;
		return 0;
	}
	if(num != _SC_NPROCESSORS_ONLN && num != _SC_NPROCESSORS_CONF)
		return EINVAL;
	uint8_t mask[128] = {};
	long res = zenos_do_syscall3(ZENOS_SYSCALL_SCHED_GETAFFINITY,
			0, sizeof(mask), reinterpret_cast<long>(mask));
	if(int e = sc_error(res); e)
		return e;
	long count = 0;
	for(size_t i = 0; i < sizeof(mask); i++)
		count += __builtin_popcount(mask[i]);
	*ret = count;
	return 0;
}

int Sysdeps<Kill>::operator()(int pid, int signal) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_KILL, pid, signal);
	return sc_error(ret);
}

int Sysdeps<GetRusage>::operator()(int scope, struct rusage *usage) {
	memset(usage, 0, sizeof(*usage));
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_GETRUSAGE, scope, reinterpret_cast<long>(usage));
	return sc_error(ret);
}

int Sysdeps<Uname>::operator()(struct utsname *buf) {
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_UNAME, reinterpret_cast<long>(buf));
	return sc_error(ret);
}

int Sysdeps<GetHostname>::operator()(char *buffer, size_t bufsize) {
	struct utsname uts{};
	int e = sysdep<Uname>(&uts);
	if(e)
		return e;
	size_t len = bounded_length(uts.nodename, sizeof(uts.nodename));
	if(len + 1 > bufsize)
		return ENAMETOOLONG;
	memcpy(buffer, uts.nodename, len);
	buffer[len] = '\0';
	return 0;
}

int Sysdeps<Mkdirat>::operator()(int dirfd, const char *path, mode_t mode) {
	char rbuf[FD_PATH_LEN];
	const char *rp;
	int re = resolve_at(dirfd, path, rbuf, sizeof(rbuf), &rp);
	if(re)
		return re;
	return sysdep<Mkdir>(rp, mode);
}

int Sysdeps<Utimensat>::operator()(int dirfd, const char *pathname, const struct timespec times[2], int flags) {
	(void)flags;
	char rbuf[FD_PATH_LEN];
	const char *rp;
	if(!pathname) {
		if(!fd_path_valid(dirfd))
			return EBADF;
		rp = fd_paths[dirfd];
	} else {
		int re = resolve_at(dirfd, pathname, rbuf, sizeof(rbuf), &rp);
		if(re)
			return re;
	}
	long mtime = -1;
	if(times) {
		if(times[1].tv_nsec == UTIME_OMIT)
			return 0;
		if(times[1].tv_nsec != UTIME_NOW)
			mtime = times[1].tv_sec;
	}
	return sc_error(zenos_do_syscall2(ZENOS_SYSCALL_UTIME, reinterpret_cast<long>(rp), mtime));
}

int Sysdeps<Readlink>::operator()(const char *path, void *buffer, size_t max_size, ssize_t *length) {
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_READLINK, reinterpret_cast<long>(path),
			reinterpret_cast<long>(buffer), max_size);
	if(int e = sc_error(ret))
		return e;
	*length = ret;
	return 0;
}

int Sysdeps<Readlinkat>::operator()(int dirfd, const char *path, void *buffer, size_t max_size, ssize_t *length) {
	char rbuf[FD_PATH_LEN];
	const char *rp;
	if(int e = resolve_at(dirfd, path, rbuf, sizeof(rbuf), &rp))
		return e;
	return sysdep<Readlink>(rp, buffer, max_size, length);
}

int Sysdeps<Ftruncate>::operator()(int fd, size_t size) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_FTRUNCATE, fd, size);
	return sc_error(ret);
}

int Sysdeps<Fallocate>::operator()(int fd, off_t offset, size_t size) {
	if(offset < 0 || !size)
		return EINVAL;
	if(size > 0xffffffffUL || static_cast<size_t>(offset) > 0xffffffffUL - size)
		return EFBIG;
	struct stat st;
	if(int e = sysdep<Stat>(fsfd_target::fd, fd, nullptr, 0, &st); e)
		return e;
	size_t end = static_cast<size_t>(offset) + size;
	if(end <= static_cast<size_t>(st.st_size))
		return 0;
	return sysdep<Ftruncate>(fd, end);
}

int Sysdeps<Link>::operator()(const char *path, const char *new_path) {
	return sc_error(zenos_do_syscall2(ZENOS_SYSCALL_LINK, (long)path, (long)new_path));
}

int Sysdeps<Linkat>::operator()(int olddirfd, const char *path, int newdirfd, const char *new_path, int) {
	char abuf[FD_PATH_LEN], bbuf[FD_PATH_LEN];
	const char *ap, *bp;
	if(int e = resolve_at(olddirfd, path, abuf, sizeof(abuf), &ap); e)
		return e;
	if(int e = resolve_at(newdirfd, new_path, bbuf, sizeof(bbuf), &bp); e)
		return e;
	return sysdep<Link>(ap, bp);
}

int Sysdeps<Symlink>::operator()(const char *target, const char *path) {
	return sc_error(zenos_do_syscall2(ZENOS_SYSCALL_SYMLINK, (long)target, (long)path));
}

int Sysdeps<Symlinkat>::operator()(const char *target, int dirfd, const char *path) {
	char rbuf[FD_PATH_LEN];
	const char *rp;
	if(int e = resolve_at(dirfd, path, rbuf, sizeof(rbuf), &rp); e)
		return e;
	return sysdep<Symlink>(target, rp);
}

int Sysdeps<SetItimer>::operator()(int which, const struct itimerval *new_value, struct itimerval *old_value) {
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_SETITIMER, which, (long)new_value, (long)old_value);
	return sc_error(ret);
}

int Sysdeps<GetItimer>::operator()(int which, struct itimerval *curr_value) {
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_SETITIMER, which, 0, (long)curr_value);
	return sc_error(ret);
}

int Sysdeps<Fsync>::operator()(int fd) {
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_FSYNC, fd);
	return sc_error(ret);
}

int Sysdeps<Fdatasync>::operator()(int fd) {
	return sysdep<Fsync>(fd);
}

int Sysdeps<Umask>::operator()(mode_t mode, mode_t *old) {
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_UMASK, mode);
	int e = sc_error(ret);
	if(e)
		return e;
	*old = ret;
	return 0;
}

int Sysdeps<Sigpending>::operator()(sigset_t *set) {
	uint64_t pending = 0;
	long ret = zenos_do_syscall1(ZENOS_SYSCALL_SIGPENDING, reinterpret_cast<long>(&pending));
	int e = sc_error(ret);
	if(e)
		return e;
	*set = static_cast<sigset_t>(pending);
	return 0;
}

int Sysdeps<ThreadSigmask>::operator()(int how, const sigset_t *__restrict set,
		sigset_t *__restrict retrieve) {
	return sysdep<Sigprocmask>(how, set, retrieve);
}

int Sysdeps<Truncate>::operator()(const char *path, off_t length) {
	int fd;
	if(int e = sysdep<Open>(path, O_WRONLY, 0, &fd); e)
		return e;
	int e = sysdep<Ftruncate>(fd, length);
	sysdep<Close>(fd);
	return e;
}

int Sysdeps<Tcgetwinsize>::operator()(int fd, struct winsize *winsz) {
	int result;
	return sysdep<Ioctl>(fd, TIOCGWINSZ, winsz, &result);
}

int Sysdeps<Tcsetwinsize>::operator()(int fd, const struct winsize *winsz) {
	int result;
	return sysdep<Ioctl>(fd, TIOCSWINSZ, const_cast<struct winsize *>(winsz), &result);
}

int Sysdeps<SetResuid>::operator()(uid_t r, uid_t e, uid_t s) {
	return sc_error(zenos_do_syscall3(ZENOS_SYSCALL_SETRESUID, r, e, s));
}

int Sysdeps<SetReuid>::operator()(uid_t r, uid_t e) {
	return sc_error(zenos_do_syscall3(ZENOS_SYSCALL_SETRESUID, r, e, e));
}

int Sysdeps<SetUid>::operator()(uid_t id) {
	bool root = !zenos_do_syscall0(ZENOS_SYSCALL_GETEUID);
	return sc_error(zenos_do_syscall3(ZENOS_SYSCALL_SETRESUID, root ? id : (uid_t)-1, id, root ? id : (uid_t)-1));
}

int Sysdeps<SetEuid>::operator()(uid_t id) {
	return sc_error(zenos_do_syscall3(ZENOS_SYSCALL_SETRESUID, (uid_t)-1, id, (uid_t)-1));
}

int Sysdeps<GetResuid>::operator()(uid_t *r, uid_t *e, uid_t *s) {
	return sc_error(zenos_do_syscall3(ZENOS_SYSCALL_GETRESUID, (long)r, (long)e, (long)s));
}

int Sysdeps<SetResgid>::operator()(gid_t r, gid_t e, gid_t s) {
	return sc_error(zenos_do_syscall3(ZENOS_SYSCALL_SETRESGID, r, e, s));
}

int Sysdeps<SetRegid>::operator()(gid_t r, gid_t e) {
	return sc_error(zenos_do_syscall3(ZENOS_SYSCALL_SETRESGID, r, e, e));
}

int Sysdeps<SetGid>::operator()(gid_t id) {
	bool root = !zenos_do_syscall0(ZENOS_SYSCALL_GETEUID);
	return sc_error(zenos_do_syscall3(ZENOS_SYSCALL_SETRESGID, root ? id : (gid_t)-1, id, root ? id : (gid_t)-1));
}

int Sysdeps<SetEgid>::operator()(gid_t id) {
	return sc_error(zenos_do_syscall3(ZENOS_SYSCALL_SETRESGID, (gid_t)-1, id, (gid_t)-1));
}

int Sysdeps<GetResgid>::operator()(gid_t *r, gid_t *e, gid_t *s) {
	return sc_error(zenos_do_syscall3(ZENOS_SYSCALL_GETRESGID, (long)r, (long)e, (long)s));
}

int Sysdeps<GetGroups>::operator()(size_t size, gid_t *list, int *ret) {
	long n = zenos_do_syscall2(ZENOS_SYSCALL_GETGROUPS, size, (long)list);
	if(n < 0)
		return -n;
	*ret = n;
	return 0;
}

int Sysdeps<SetGroups>::operator()(size_t size, const gid_t *list) {
	return sc_error(zenos_do_syscall2(ZENOS_SYSCALL_SETGROUPS, size, (long)list));
}

int Sysdeps<PosixMadvise>::operator()(void *addr, size_t length, int advice) {
	(void)addr;
	(void)length;
	(void)advice;
	return 0;
}

int Sysdeps<Fadvise>::operator()(int fd, off_t offset, off_t length, int advice) {
	(void)fd;
	(void)offset;
	(void)length;
	(void)advice;
	return 0;
}

int Sysdeps<Chmod>::operator()(const char *pathname, mode_t mode) {
	return sc_error(zenos_do_syscall2(ZENOS_SYSCALL_CHMOD, (long)pathname, mode));
}

int Sysdeps<Fchmod>::operator()(int fd, mode_t mode) {
	if(fd_path_valid(fd) && fd_paths[fd][0])
		return sysdep<Chmod>(fd_paths[fd], mode);
	struct stat st{};
	return sysdep<Stat>(fsfd_target::fd, fd, nullptr, 0, &st);
}

int Sysdeps<Fchmodat>::operator()(int fd, const char *pathname, mode_t mode, int flags) {
	(void)flags;
	char rbuf[FD_PATH_LEN];
	const char *rp;
	int re = resolve_at(fd, pathname, rbuf, sizeof(rbuf), &rp);
	if(re)
		return re;
	return sysdep<Chmod>(rp, mode);
}

int Sysdeps<Fchownat>::operator()(int dirfd, const char *pathname, uid_t owner, gid_t group, int flags) {
	char rbuf[FD_PATH_LEN];
	const char *rp;
	int re = resolve_at(dirfd, pathname, rbuf, sizeof(rbuf), &rp);
	if(re)
		return re;
	struct stat st{};
	if((flags & AT_SYMLINK_NOFOLLOW)
			&& !sysdep<Stat>(fsfd_target::path, -1, rp, AT_SYMLINK_NOFOLLOW, &st)
			&& S_ISLNK(st.st_mode))
		return 0;
	return sc_error(zenos_do_syscall3(ZENOS_SYSCALL_CHOWN, (long)rp, owner, group));
}

[[noreturn]] void Sysdeps<ThreadExit>::operator()() {
	zenos_do_syscall1(ZENOS_SYSCALL_THREAD_EXIT, 0);
	__builtin_unreachable();
}

pid_t Sysdeps<FutexTid>::operator()() {
	return zenos_do_syscall0(ZENOS_SYSCALL_GETTID);
}

pid_t Sysdeps<GetTid>::operator()() {
	return zenos_do_syscall0(ZENOS_SYSCALL_GETTID);
}

int Sysdeps<Tgkill>::operator()(int tgid, int tid, int sig) {
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_TGKILL, tgid, tid, sig);
	return sc_error(ret);
}

int Sysdeps<Socket>::operator()(int domain, int type, int protocol, int *fd) {
	int base_type = type & ~(SOCK_CLOEXEC | SOCK_NONBLOCK);
	if(domain == AF_INET) {
		if(base_type != SOCK_STREAM)
			return EPROTONOSUPPORT;
		if(protocol != 0 && protocol != IPPROTO_TCP)
			return EPROTONOSUPPORT;
		long kt = base_type;
		if(type & SOCK_NONBLOCK)
			kt |= 0x800;
		if(type & SOCK_CLOEXEC)
			kt |= 0x80000;
		long ret = zenos_do_syscall3(ZENOS_SYSCALL_SOCKET, domain, kt, protocol);
		int e = finish_fd(ret, fd);
		if(!e) {
			set_inet_socket(*fd, true);
			if(*fd >= 0 && static_cast<size_t>(*fd) < sizeof(inet_nonblock))
				inet_nonblock[*fd] = (type & SOCK_NONBLOCK) != 0;
		}
		return e;
	}
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_UNIX_SOCKET, domain, type);
	return finish_fd(ret, fd);
}

int Sysdeps<Bind>::operator()(int fd, const struct sockaddr *addr, socklen_t addrlen) {
	(void)addrlen;
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_UNIX_BIND,
			fd, reinterpret_cast<long>(addr));
	return sc_error(ret);
}

int Sysdeps<Listen>::operator()(int fd, int backlog) {
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_UNIX_LISTEN, fd, backlog);
	return sc_error(ret);
}

int Sysdeps<Accept>::operator()(int fd, int *newfd, struct sockaddr *addr, socklen_t *addrlen, int flags) {
	long ret = zenos_do_syscall4(ZENOS_SYSCALL_UNIX_ACCEPT, fd,
			reinterpret_cast<long>(addr), reinterpret_cast<long>(addrlen), flags);
	return finish_fd(ret, newfd);
}

int Sysdeps<Connect>::operator()(int fd, const struct sockaddr *addr, socklen_t addrlen) {
	if((addr && addr->sa_family == AF_INET) || is_inet_socket(fd)) {
		if(!addr || addrlen < sizeof(struct sockaddr_in))
			return EINVAL;
		long ret = zenos_do_syscall3(ZENOS_SYSCALL_CONNECT,
				fd, reinterpret_cast<long>(addr), addrlen);
		int e = sc_error(ret);
		if(!e)
			set_inet_socket(fd, true);
		return e;
	}
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_UNIX_CONNECT,
			fd, reinterpret_cast<long>(addr));
	return sc_error(ret);
}

int Sysdeps<MsgSend>::operator()(int fd, const struct msghdr *msg, int flags, ssize_t *bytes_written) {
	if (!msg || !msg->msg_iov || msg->msg_iovlen == 0)
		return EINVAL;
	ssize_t total = 0;
	if(is_inet_socket(fd)) {
		for (size_t i = 0; i < msg->msg_iovlen; i++) {
			long ret = zenos_do_syscall4(ZENOS_SYSCALL_SEND,
					fd,
					reinterpret_cast<long>(msg->msg_iov[i].iov_base),
					msg->msg_iov[i].iov_len,
					flags);
			int e = sc_error(ret);
			if(e) return e;
			total += ret;
			if((size_t)ret < msg->msg_iov[i].iov_len)
				break;
		}
		*bytes_written = total;
		return 0;
	}
	int fds[16];
	unsigned int nfds = 0;
	for(struct cmsghdr *c = CMSG_FIRSTHDR(msg); c; c = CMSG_NXTHDR(msg, c)) {
		if(c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS)
			return EINVAL;
		size_t n = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
		for(size_t i = 0; i < n; i++) {
			if(nfds == 16)
				return EINVAL;
			fds[nfds++] = reinterpret_cast<int *>(CMSG_DATA(c))[i];
		}
	}
	zenos_unix_msg um = {};
	um.iov = reinterpret_cast<unsigned long>(msg->msg_iov);
	um.iovlen = msg->msg_iovlen;
	um.fds = reinterpret_cast<unsigned long>(fds);
	um.nfds = nfds;
	um.flags = flags;
	um.name = reinterpret_cast<unsigned long>(msg->msg_name);
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_UNIX_SENDMSG, fd, reinterpret_cast<long>(&um));
	int e = sc_error(ret);
	if(e)
		return e;
	*bytes_written = ret;
	return 0;
}

int Sysdeps<MsgRecv>::operator()(int fd, struct msghdr *msg, int flags, ssize_t *bytes_read) {
	if (!msg || !msg->msg_iov || msg->msg_iovlen == 0)
		return EINVAL;
	ssize_t total = 0;
	if(is_inet_socket(fd)) {
		for (size_t i = 0; i < msg->msg_iovlen; i++) {
			long ret = zenos_do_syscall4(ZENOS_SYSCALL_RECV,
					fd,
					reinterpret_cast<long>(msg->msg_iov[i].iov_base),
					msg->msg_iov[i].iov_len,
					flags);
			int e = sc_error(ret);
			if(e) return e;
			total += ret;
			if((size_t)ret < msg->msg_iov[i].iov_len)
				break;
		}
		*bytes_read = total;
		return 0;
	}
	int fds[16];
	unsigned int cap = 0;
	if(msg->msg_control && msg->msg_controllen >= CMSG_LEN(sizeof(int))) {
		cap = (msg->msg_controllen - CMSG_LEN(0)) / sizeof(int);
		if(cap > 16)
			cap = 16;
	}
	zenos_unix_msg um = {};
	um.iov = reinterpret_cast<unsigned long>(msg->msg_iov);
	um.iovlen = msg->msg_iovlen;
	um.fds = reinterpret_cast<unsigned long>(fds);
	um.nfds = cap;
	um.flags = flags;
	um.name = reinterpret_cast<unsigned long>(msg->msg_name);
	um.namelen = msg->msg_name ? msg->msg_namelen : 0;
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_UNIX_RECVMSG, fd, reinterpret_cast<long>(&um));
	int e = sc_error(ret);
	if(e)
		return e;
	msg->msg_flags = um.flags & (MSG_TRUNC | MSG_CTRUNC);
	if(msg->msg_name && um.namelen)
		msg->msg_namelen = um.namelen;
	if(um.nfds) {
		struct cmsghdr *c = CMSG_FIRSTHDR(msg);
		c->cmsg_level = SOL_SOCKET;
		c->cmsg_type = SCM_RIGHTS;
		c->cmsg_len = CMSG_LEN(um.nfds * sizeof(int));
		memcpy(CMSG_DATA(c), fds, um.nfds * sizeof(int));
		msg->msg_controllen = CMSG_SPACE(um.nfds * sizeof(int));
	} else {
		msg->msg_controllen = 0;
	}
	*bytes_read = ret;
	return 0;
}

int Sysdeps<Sockname>::operator()(int fd, struct sockaddr *addr, socklen_t max_addr_length,
		socklen_t *actual_length) {
	long ret = zenos_do_syscall4(ZENOS_SYSCALL_GETSOCKNAME,
			fd, reinterpret_cast<long>(addr), max_addr_length,
			reinterpret_cast<long>(actual_length));
	int e = sc_error(ret);
	return e;
}

int Sysdeps<GetSockopt>::operator()(int fd, int layer, int number, void *buffer, socklen_t *size) {
	if(buffer && size) {
		unsigned int len = *size;
		long ret = zenos_do_syscall5(ZENOS_SYSCALL_GETSOCKOPT, fd, layer, number,
				reinterpret_cast<long>(buffer), reinterpret_cast<long>(&len));
		int e = sc_error(ret);
		if(e)
			return e;
		*size = len;
		return 0;
	}
	return EFAULT;
}

int Sysdeps<SetSockopt>::operator()(int fd, int layer, int number, const void *buffer, socklen_t size) {
	(void)fd; (void)layer; (void)number; (void)buffer; (void)size;
	return 0;
}

int Sysdeps<Shutdown>::operator()(int fd, int how) {
	if(is_inet_socket(fd)) {
		long ret = zenos_do_syscall2(ZENOS_SYSCALL_SOCK_SHUTDOWN, fd, how);
		return sc_error(ret);
	}
	long ret = zenos_do_syscall2(ZENOS_SYSCALL_UNIX_SHUTDOWN, fd, how);
	return sc_error(ret);
}

int Sysdeps<Peername>::operator()(int fd, struct sockaddr *addr, socklen_t max_addr_length,
		socklen_t *actual_length) {
	long ret = zenos_do_syscall4(ZENOS_SYSCALL_GETPEERNAME,
			fd, reinterpret_cast<long>(addr), max_addr_length,
			reinterpret_cast<long>(actual_length));
	return sc_error(ret);
}

int Sysdeps<Socketpair>::operator()(int domain, int type_and_flags, int proto, int *fds) {
	(void)proto;
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_UNIX_SOCKETPAIR, domain,
			type_and_flags, reinterpret_cast<long>(fds));
	return sc_error(ret);
}

int Sysdeps<SetScheduler>::operator()(pid_t pid, int policy, const struct sched_param *param) {
	return sc_error(zenos_do_syscall3(138, pid, policy, reinterpret_cast<long>(param)));
}

int Sysdeps<GetScheduler>::operator()(pid_t pid, int *policy) {
	long ret = zenos_do_syscall1(139, pid);
	int e = sc_error(ret);
	if(!e)
		*policy = ret;
	return e;
}

int Sysdeps<Mlock>::operator()(const void *addr, size_t length) {
	return sc_error(zenos_do_syscall2(140, reinterpret_cast<long>(addr), length));
}

int Sysdeps<Munlock>::operator()(const void *, size_t) {
	return 0;
}

int Sysdeps<SetPriority>::operator()(int which, id_t who, int prio) {
	return sc_error(zenos_do_syscall3(141, which, who, prio));
}

int Sysdeps<GetPriority>::operator()(int which, id_t who, int *value) {
	long ret = zenos_do_syscall2(142, which, who);
	int e = sc_error(ret);
	if(!e)
		*value = 20 - ret;
	return e;
}

} // namespace mlibc
