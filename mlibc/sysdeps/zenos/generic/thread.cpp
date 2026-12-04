#include <errno.h>
#include <sys/mman.h>
#include <bits/ensure.h>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/tcb.hpp>
#include "syscall.h"

extern "C" void __mlibc_thread_entry();

extern "C" void __mlibc_thread_trampoline(void *(*fn)(void *), Tcb *tcb, void *arg) {
	if(mlibc::sysdep<TcbSet>(tcb))
		__ensure(!"TcbSet failed in thread trampoline");

	while(__atomic_load_n(&tcb->tid, __ATOMIC_RELAXED) == 0)
		mlibc::sysdep<FutexWait>(&tcb->tid, 0, nullptr);

	__atomic_fetch_or(&tcb->cancelBits, tcbCancelEnableBit, __ATOMIC_RELAXED);

	tcb->invokeThreadFunc(reinterpret_cast<void *>(fn), arg);

	mlibc::thread_exit(tcb->returnValue);
}

namespace mlibc {

int Sysdeps<PrepareStack>::operator()(void **stack, void *entry, void *arg, void *tcb, size_t *stack_size, size_t *guard_size, void **stack_base) {
	static constexpr size_t default_stack = 0x400000;

	*guard_size = 0;
	*stack_size = *stack_size ? *stack_size : default_stack;

	if(!*stack) {
		*stack_base = mmap(nullptr, *stack_size, PROT_READ | PROT_WRITE,
				MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if(*stack_base == MAP_FAILED)
			return errno;
	} else {
		*stack_base = *stack;
	}

	void **sp = reinterpret_cast<void **>(reinterpret_cast<uintptr_t>(*stack_base) + *stack_size);
	*--sp = arg;
	*--sp = tcb;
	*--sp = entry;
	*stack = sp;
	return 0;
}

int Sysdeps<Clone>::operator()(void *tcb, pid_t *pid_out, void *stack) {
	long ret = zenos_do_syscall3(ZENOS_SYSCALL_CLONE_THREAD,
			reinterpret_cast<long>(&__mlibc_thread_entry),
			reinterpret_cast<long>(stack), reinterpret_cast<long>(tcb));
	if(ret < 0)
		return static_cast<int>(-ret);
	*pid_out = static_cast<pid_t>(ret);
	return 0;
}

} // namespace mlibc
