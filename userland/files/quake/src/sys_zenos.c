#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include <sched.h>
#include <unistd.h>
#include <sys/stat.h>
#include "quakedef.h"

#define MAX_HANDLES 32

qboolean isDedicated;

static FILE *sys_handles[MAX_HANDLES];

void ZEN_PumpEvents(void);
int ZEN_WMOnline(void);

static int findhandle(void)
{
    int i;
    for (i = 1; i < MAX_HANDLES; i++)
        if (!sys_handles[i])
            return i;
    Sys_Error("out of handles");
    return -1;
}

static int filelength(FILE *f)
{
    long pos = ftell(f);
    long end;
    fseek(f, 0, SEEK_END);
    end = ftell(f);
    fseek(f, pos, SEEK_SET);
    return (int)end;
}

int Sys_FileOpenRead(char *path, int *hndl)
{
    FILE *f = fopen(path, "rb");
    int i;
    if (!f) {
        *hndl = -1;
        return -1;
    }
    i = findhandle();
    sys_handles[i] = f;
    *hndl = i;
    return filelength(f);
}

int Sys_FileOpenWrite(char *path)
{
    int i = findhandle();
    FILE *f = fopen(path, "wb");
    if (!f)
        Sys_Error("Error opening %s", path);
    sys_handles[i] = f;
    return i;
}

void Sys_FileClose(int handle)
{
    fclose(sys_handles[handle]);
    sys_handles[handle] = NULL;
}

void Sys_FileSeek(int handle, int position)
{
    fseek(sys_handles[handle], position, SEEK_SET);
}

int Sys_FileRead(int handle, void *dest, int count)
{
    return (int)fread(dest, 1, (size_t)count, sys_handles[handle]);
}

int Sys_FileWrite(int handle, void *data, int count)
{
    return (int)fwrite(data, 1, (size_t)count, sys_handles[handle]);
}

int Sys_FileTime(char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) {
        fclose(f);
        return 1;
    }
    return -1;
}

void Sys_mkdir(char *path)
{
    mkdir(path, 0777);
}

void Sys_MakeCodeWriteable(unsigned long startaddr, unsigned long length)
{
}

void Sys_DebugLog(char *file, char *fmt, ...)
{
}

void Sys_Error(char *error, ...)
{
    va_list argptr;
    char text[1024];
    va_start(argptr, error);
    vsnprintf(text, sizeof(text), error, argptr);
    va_end(argptr);
    fprintf(stderr, "Error: %s\n", text);
    Host_Shutdown();
    exit(1);
}

void Sys_Printf(char *fmt, ...)
{
    va_list argptr;
    char text[2048];
    va_start(argptr, fmt);
    vsnprintf(text, sizeof(text), fmt, argptr);
    va_end(argptr);
    fputs(text, stdout);
    fflush(stdout);
}

void Sys_Quit(void)
{
    Host_Shutdown();
    exit(0);
}

double Sys_FloatTime(void)
{
    static int started;
    static time_t base;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    if (!started) {
        started = 1;
        base = ts.tv_sec;
    }
    return (double)(ts.tv_sec - base) + ts.tv_nsec / 1000000000.0;
}

char *Sys_ConsoleInput(void)
{
    return NULL;
}

void Sys_Sleep(void)
{
    sched_yield();
}

void Sys_SendKeyEvents(void)
{
    ZEN_PumpEvents();
}

void Sys_LowFPPrecision(void)
{
}

void Sys_HighFPPrecision(void)
{
}

void Sys_SetFPCW(void)
{
}

int main(int argc, char **argv)
{
    quakeparms_t parms;
    double oldtime, newtime;
    int j;

    if (!ZEN_WMOnline()) {
        fprintf(stderr, "%s: WM unreachable.\n", argv[0]);
        return -1;
    }

    memset(&parms, 0, sizeof(parms));
    COM_InitArgv(argc, argv);
    parms.argc = com_argc;
    parms.argv = com_argv;
    parms.memsize = 24 * 1024 * 1024;
    j = COM_CheckParm("-mem");
    if (j)
        parms.memsize = (int)(Q_atof(com_argv[j + 1]) * 1024 * 1024);
    parms.membase = malloc((size_t)parms.memsize);
    if (!parms.membase) {
        fprintf(stderr, "quake: cannot allocate %d bytes\n", parms.memsize);
        return -1;
    }
    parms.basedir = "/";

    Host_Init(&parms);

    oldtime = Sys_FloatTime();
    while (1) {
        newtime = Sys_FloatTime();
        Host_Frame((float)(newtime - oldtime));
        oldtime = newtime;
        sched_yield();
    }
    return 0;
}
