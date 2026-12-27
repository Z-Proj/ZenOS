#ifndef ZRUN_H
#define ZRUN_H

#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define ZRUN_AUTH_FAILED 77
#define ZRUN_CANCELLED 126

typedef struct
{
    pid_t pid;
    int err;
} zrun_t;

static inline int zrun_start(zrun_t *r, char *const argv[], const char *input, size_t len)
{
    int in[2], err[2];
    r->pid = 0;
    if (pipe(in))
        return -1;
    if (pipe(err))
    {
        close(in[0]);
        close(in[1]);
        return -1;
    }
    signal(SIGPIPE, SIG_IGN);
    pid_t p = fork();
    if (!p)
    {
        int null = open("/dev/null", O_WRONLY);
        dup2(in[0], 0);
        dup2(null, 1);
        dup2(err[1], 2);
        close(in[0]);
        close(in[1]);
        close(err[0]);
        close(err[1]);
        if (null > 2)
            close(null);
        execv(argv[0], argv);
        _exit(127);
    }
    close(in[0]);
    close(err[1]);
    if (p > 0 && len)
        (void)!write(in[1], input, len);
    close(in[1]);
    if (p < 0)
    {
        close(err[0]);
        return -1;
    }
    r->pid = p;
    r->err = err[0];
    return 0;
}

static inline int zrun_poll(zrun_t *r, char *msg, size_t size)
{
    int status = 0;
    pid_t got = waitpid(r->pid, &status, WNOHANG);
    if (!got)
        return -1;
    char buf[512];
    ssize_t n = 0, k;
    while (n < (ssize_t)sizeof(buf) - 1 && (k = read(r->err, buf + n, sizeof(buf) - 1 - (size_t)n)) > 0)
        n += k;
    close(r->err);
    r->pid = 0;
    while (n && buf[n - 1] == '\n')
        n--;
    buf[n] = '\0';
    char *last = strrchr(buf, '\n');
    strncpy(msg, last ? last + 1 : buf, size - 1);
    msg[size - 1] = '\0';
    return got > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

#endif
