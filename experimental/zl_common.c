#define _GNU_SOURCE
#include <errno.h>
#include <stdarg.h>
#include <sys/mman.h>
#include "userlib.h"

#define MAX_SHM 64

int __real_open(const char *path, int flags, ...);
FILE *__real_fopen(const char *path, const char *mode);
int __real_stat(const char *path, struct stat *st);
DIR *__real_opendir(const char *path);
int __real_mkdir(const char *path, mode_t mode);
int __real_rmdir(const char *path);
int __real_unlink(const char *path);

pid_t zl_children[64];

static struct { char name[64]; void *addr; size_t size; } maps[MAX_SHM];

static const char *runtime_dir(void)
{
    static char dir[108];
    if (!dir[0]) {
        const char *env = getenv("HARP_RUNTIME");
        if (env)
            snprintf(dir, sizeof(dir), "%s", env);
        else
            snprintf(dir, sizeof(dir), "/tmp/harp-%u", (unsigned)getuid());
        mkdir(dir, 0700);
    }
    return dir;
}

const char *zl_path(const char *path, char *out, size_t cap)
{
    static const char *prefixes[] = {"/lib/harp", "/lib/fonts", "/usr/share/icons/zenicons",
                                     "/sys/icons.conf", "/sys/crash", "/bin/", "/root"};
    const char *root = getenv("HARP_ROOT");
    const char *p = path;
    while (p[0] == '/' && p[1] == '/')
        p++;
    for (size_t i = 0; root && i < sizeof(prefixes) / sizeof(prefixes[0]); i++)
        if (!strncmp(p, prefixes[i], strlen(prefixes[i]))) {
            snprintf(out, cap, "%s%s", root, p);
            return out;
        }
    return path;
}

#ifndef HARP_SERVER
int __wrap_open(const char *path, int flags, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, flags);
    int mode = (flags & O_CREAT) ? va_arg(ap, int) : 0;
    va_end(ap);
    return __real_open(zl_path(path, buf, sizeof(buf)), flags, mode);
}
#endif

FILE *__wrap_fopen(const char *path, const char *mode)
{
    char buf[1024];
    return __real_fopen(zl_path(path, buf, sizeof(buf)), mode);
}

int __wrap_stat(const char *path, struct stat *st)
{
    char buf[1024];
    return __real_stat(zl_path(path, buf, sizeof(buf)), st);
}

DIR *__wrap_opendir(const char *path)
{
    char buf[1024];
    return __real_opendir(zl_path(path, buf, sizeof(buf)));
}

int __wrap_mkdir(const char *path, mode_t mode)
{
    char buf[1024];
    return __real_mkdir(zl_path(path, buf, sizeof(buf)), mode);
}

int __wrap_rmdir(const char *path)
{
    char buf[1024];
    return __real_rmdir(zl_path(path, buf, sizeof(buf)));
}

int __wrap_unlink(const char *path)
{
    char buf[1024];
    return __real_unlink(zl_path(path, buf, sizeof(buf)));
}

static void socket_path(const char *name, char *out, size_t cap)
{
    snprintf(out, cap, "%s/%s", runtime_dir(), name);
}

int socket_create(const char *name)
{
    char path[192];
    socket_path(name, path, sizeof(path));
    return mkfifo(path, 0600);
}

int socket_open(const char *name, socket_file_t **file)
{
    char path[192];
    socket_path(name, path, sizeof(path));
    int fd = __real_open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return -1;
    *file = malloc(sizeof(**file));
    if (!*file) {
        close(fd);
        return -1;
    }
    (*file)->fd = fd;
    return 0;
}

ssize_t socket_read(socket_file_t *file, void *buf, uint32_t size, uint32_t *bytes_read)
{
    ssize_t n = read(file->fd, buf, size);
    if (bytes_read)
        *bytes_read = n > 0 ? (uint32_t)n : 0;
    return n;
}

ssize_t socket_write(socket_file_t *file, const void *buf, uint32_t size)
{
    return write(file->fd, buf, size);
}

int socket_close(socket_file_t *file)
{
    if (!file)
        return -1;
    close(file->fd);
    free(file);
    return 0;
}

int socket_delete(const char *name)
{
    char path[192];
    socket_path(name, path, sizeof(path));
    return unlink(path);
}

int socket_exists(const char *name)
{
    char path[192];
    socket_path(name, path, sizeof(path));
    return access(path, F_OK) == 0;
}

uint32_t socket_available(socket_file_t *file)
{
    int n = 0;
    return ioctl(file->fd, FIONREAD, &n) < 0 ? 0 : (uint32_t)n;
}

static void shm_path(const char *name, char *out, size_t cap)
{
    snprintf(out, cap, "/harp%u_%s", (unsigned)getuid(), name);
}

static int shm_attach(const char *name, size_t size, int flags, shm_info_t *info)
{
    char path[96];
    struct stat st;
    int slot = 0;
    while (slot < MAX_SHM && maps[slot].addr)
        slot++;
    if (slot == MAX_SHM)
        return -1;
    shm_path(name, path, sizeof(path));
    int fd = shm_open(path, flags, 0600);
    if (fd < 0)
        return -1;
    if (((flags & O_CREAT) && ftruncate(fd, size) < 0) || fstat(fd, &st) < 0 || !st.st_size) {
        close(fd);
        return -1;
    }
    void *addr = mmap(NULL, st.st_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (addr == MAP_FAILED)
        return -1;
    snprintf(maps[slot].name, sizeof(maps[slot].name), "%s", name);
    maps[slot].addr = info->addr = addr;
    maps[slot].size = info->size = st.st_size;
    return 0;
}

int zen_shm_create(const char *name, size_t size, shm_info_t *info)
{
    return shm_attach(name, size, O_RDWR | O_CREAT | O_TRUNC, info);
}

int zen_shm_open(const char *name, shm_info_t *info)
{
    return shm_attach(name, 0, O_RDWR, info);
}

int zen_shm_close(const char *name)
{
    for (int i = 0; i < MAX_SHM; i++)
        if (maps[i].addr && !strcmp(maps[i].name, name)) {
            munmap(maps[i].addr, maps[i].size);
            maps[i].addr = NULL;
#ifdef HARP_SERVER
            char path[96];
            shm_path(name, path, sizeof(path));
            shm_unlink(path);
#endif
            return 0;
        }
    return -1;
}

int zen_spawn(const char *path, char *const argv[])
{
    char buf[1024];
    const char *real = zl_path(path, buf, sizeof(buf));
    if (access(real, X_OK))
        return -1;
    pid_t pid = fork();
    if (!pid) {
        execv(real, argv);
        _exit(127);
    }
    for (int i = 0; i < 64; i++)
        if (!zl_children[i] || kill(zl_children[i], 0)) {
            zl_children[i] = pid > 0 ? pid : 0;
            break;
        }
    return pid;
}

#ifndef HARP_SERVER
void zen_sleep_ms(uint32_t ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000};
    nanosleep(&ts, NULL);
}
#endif
