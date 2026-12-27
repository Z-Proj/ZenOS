#pragma once

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include "../userlib.h"

#define QTFM_BIN "/bin/qtfm"
#define QTFM_PATH_MAX 512

typedef struct
{
    int pid;
    char out[64];
} qtfm_dialog_t;

static inline int qtfm_dialog_start(qtfm_dialog_t *d, const char *mode, const char *title,
                                     const char *dir, const char *filter,
                                     const char *name, const char *text)
{
    static unsigned seq;
    const char *keys[] = {"--title", "--dir", "--filter", "--name", "--text", "--out"};
    const char *vals[] = {title, dir, filter, name, text, d->out};
    char *argv[16];
    int n = 0;

    snprintf(d->out, sizeof(d->out), "/.qtfm_%d_%u", (int)getpid(), seq++);
    unlink(d->out);
    argv[n++] = (char *)QTFM_BIN;
    argv[n++] = (char *)mode;
    for (int i = 0; i < 6; i++)
    {
        if (!vals[i] || !vals[i][0])
            continue;
        argv[n++] = (char *)keys[i];
        argv[n++] = (char *)vals[i];
    }
    argv[n] = NULL;
    d->pid = zen_spawn(QTFM_BIN, argv);
    if (d->pid <= 0)
    {
        d->pid = 0;
        return -1;
    }
    return 0;
}

static inline int qtfm_dialog_finish(qtfm_dialog_t *d, char *result, size_t cap)
{
    FILE *f = fopen(d->out, "r");
    d->pid = 0;
    if (!f)
        return 0;
    size_t got = result && cap ? fread(result, 1, cap - 1, f) : 0;
    if (result && cap)
        result[got] = '\0';
    fclose(f);
    unlink(d->out);
    return 1;
}

static inline int qtfm_dialog_poll(qtfm_dialog_t *d, char *result, size_t cap)
{
    int status = 0;
    if (!d->pid)
        return 0;
    if (waitpid(d->pid, &status, WNOHANG) == 0)
        return -1;
    return qtfm_dialog_finish(d, result, cap);
}

static inline int qtfm_dialog_wait(qtfm_dialog_t *d, char *result, size_t cap)
{
    int status = 0;
    if (!d->pid)
        return 0;
    waitpid(d->pid, &status, 0);
    return qtfm_dialog_finish(d, result, cap);
}
