## Current issues in Zen:

> Signals are only delivered on syscall return, not from timer interrupts.

> Hardware faults never turn into SIGSEGV or SIGFPE.

> There's no SIGPIPE or SIGCHLD generation, and no SA_* flags.

> Fork copies every page (no copy-on-write).

> Sysinfo only redraws on input events.

> Some bugs here and there but none solid enough.

---