#include <errno.h>
#include <stdarg.h>
#include <sys/ioctl.h>

#include <bits/ensure.h>
#include <mlibc/all-sysdeps.hpp>

int ioctl(int fd, unsigned long request, ...) {
	va_list args;
	va_start(args, request);
	void *arg = va_arg(args, void *);
	va_end(args);

	int result;
	
	if(int e = mlibc::sysdep<Ioctl>(fd, request, arg, &result); e) {
		errno = e;
		return -1;
	}
	return result;
}
