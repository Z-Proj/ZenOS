#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>
#include <signal.h>
#include "../../userlib.h"

#define MAX_LINE 512
#define MAX_ARGS 64

static void _write(const char *s, uint64_t n) { _syscall3(12, 2, (uint64_t)s, n); }
static void _exit_proc(int code)              { _syscall1(1, (uint64_t)code); }

#define MSG(s) _write(s, sizeof(s) - 1)

static int _strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static long _strtol(const char *s, char **end)
{
    long n = 0;
    while (*s >= '0' && *s <= '9') n = n * 10 + (*s++ - '0');
    if (end) *end = (char *)s;
    return n;
}

static int _strlen(const char *s)
{
    int n = 0;
    while (s && s[n]) n++;
    return n;
}

static void _puts2(const char *a, const char *b)
{
    _write(a, (uint64_t)_strlen(a));
    _write(b, (uint64_t)_strlen(b));
}

static void _putnum(int n)
{
    char buf[16];
    int i = 15;
    int neg = n < 0;
    unsigned int v = neg ? (unsigned int)(-n) : (unsigned int)n;
    buf[i--] = '\0';
    do {
        buf[i--] = (char)('0' + (v % 10));
        v /= 10;
    } while (v);
    if (neg) buf[i--] = '-';
    _write(buf + i + 1, (uint64_t)(14 - i));
}

static char _buf[4096];
static int  _bfd  = -1;
static int  _bpos = 0;
static int  _blen = 0;

static int _nextc(void)
{
    if (_bpos >= _blen) {
        _blen = (int)_sc_ret(_syscall3(11, (uint64_t)(unsigned)_bfd, (uint64_t)_buf, sizeof(_buf)));
        _bpos = 0;
        if (_blen <= 0) return -1;
    }
    return (unsigned char)_buf[_bpos++];
}

static int _readline(char *dst, int cap)
{
    int n = 0, c;
    while ((c = _nextc()) >= 0 && c != '\n') {
        if (n < cap - 1) dst[n++] = (char)c;
    }
    if (c < 0 && n == 0) return -1;
    dst[n] = '\0';
    return n;
}

static int _parse_args(char *line, char *argv[], int max)
{
    int argc = 0;
    while (*line && argc < max - 1) {
        while (*line == ' ' || *line == '\t') line++;
        if (!*line) break;
        if (*line == '"') {
            line++;
            argv[argc++] = line;
            while (*line && *line != '"') line++;
            if (*line) *line++ = '\0';
        } else {
            argv[argc++] = line;
            while (*line && *line != ' ' && *line != '\t') line++;
            if (*line) *line++ = '\0';
        }
    }
    argv[argc] = NULL;
    return argc;
}

static void _handle_sleep(const char *arg)
{
    if (!arg || !*arg) { MSG("\x1b[38;2;255;165;0mInit: !sleep missing arg\x1b[0m\n"); return; }
    char *end;
    long secs = _strtol(arg, &end);
    if (*end != '\0' || secs < 0) { MSG("\x1b[38;2;255;165;0mInit: !sleep bad arg\x1b[0m\n"); return; }
    zen_sleep_ms((uint32_t)(secs * 1000));
}

static volatile sig_atomic_t _power_sig;

static void _on_power(int sig) { _power_sig = sig; }

static void _reap(void)
{
    int st = 0;
    while ((int)_sc_ret(_syscall3(48, (uint64_t)(unsigned)-1, (uint64_t)&st, 1)) > 0)
        ;
}

static void _power_down(int restart)
{
    MSG("Init: stopping processes\n");
    kill(-1, SIGTERM);
    for (int i = 0; i < 50 && kill(-1, 0) == 0; i++) {
        _reap();
        zen_sleep_ms(100);
    }
    kill(-1, SIGKILL);
    zen_sleep_ms(100);
    _reap();
    if (restart)
        zen_reboot();
    else
        zen_shutdown();
}

static void _perm(const char *path, mode_t mode, uid_t uid, gid_t gid)
{
    chown(path, uid, gid);
    chmod(path, mode);
}

static void _own_file(const char *path, uid_t uid, gid_t gid)
{
    struct stat st;
    if (lstat(path, &st) && errno == ENOENT)
    {
        close(open(path, O_WRONLY | O_CREAT | O_EXCL, 0644));
        if (lstat(path, &st))
            return;
    }
    else if (lstat(path, &st))
        return;
    if (S_ISREG(st.st_mode) && st.st_nlink <= 1)
        chown(path, uid, gid);
}

static void _own_tree(const char *path, uid_t uid, gid_t gid, int depth)
{
    struct stat st;
    if (lstat(path, &st))
        return;
    int dir = S_ISDIR(st.st_mode);
    if (!dir && !(S_ISREG(st.st_mode) && st.st_nlink <= 1))
        return;
    if (st.st_uid != uid)
        chown(path, uid, gid);
    if (!dir || depth >= 12)
        return;
    DIR *d = opendir(path);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char sub[512];
        if (!_strcmp(e->d_name, ".") || !_strcmp(e->d_name, ".."))
            continue;
        snprintf(sub, sizeof(sub), "%s/%s", path, e->d_name);
        _own_tree(sub, uid, gid, depth + 1);
    }
    if (d)
        closedir(d);
}

static int _is_system(const char *name)
{
    static const char *sys[] = {".", "..", "bin", "sbin", "lib", "lib64", "usr", "dev", "etc", "sys", "boot",
                                "EFI", "root", "proc", "mnt", "home", "tmp", "share", "certs", "lost+found"};
    for (unsigned i = 0; i < sizeof(sys) / sizeof(*sys); i++)
        if (!_strcmp(name, sys[i]))
            return 1;
    return 0;
}

static void _own_data(uid_t uid, gid_t gid)
{
    DIR *d = opendir("/");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char path[512];
        if (_is_system(e->d_name))
            continue;
        snprintf(path, sizeof(path), "/%s", e->d_name);
        _own_tree(path, uid, gid, 0);
    }
    if (d)
        closedir(d);
}

static void _secure_system(void)
{
    static const char *suid[] = {"/bin/sudo", "/bin/pls", "/bin/su", "/bin/passwd", "/bin/checkpass"};
    for (int i = 0; i < 5; i++)
        _perm(suid[i], 04755, 0, 0);
    mkdir("/root", 0700);
    mkdir("/tmp", 0777);
    mkdir("/home", 0755);
    _perm("/root", 0700, 0, 0);
    _perm("/tmp", 01777, 0, 0);
    _perm("/home", 0755, 0, 0);
    _perm("/etc/passwd", 0644, 0, 0);
    _perm("/etc/group", 0644, 0, 0);
    _perm("/etc/shadow", 0600, 0, 0);

    struct passwd *pw;
    int primary = 1;
    setpwent();
    while ((pw = getpwent())) {
        if (pw->pw_uid < 1000)
            continue;
        mkdir(pw->pw_dir, 0750);
        _perm(pw->pw_dir, 0750, pw->pw_uid, pw->pw_gid);
        if (primary) {
            static const char *cfg[] = {"/lib/harp/harp.cfg", "/lib/harp/wallpaper.cfg", "/lib/harp/sound.cfg", "/sys/icons.conf"};
            struct stat st;
            chown("/lib/harp", 0, 0);
            mkdir("/lib/harp/scrshot", 0755);
            if (!lstat("/lib/harp/scrshot", &st) && S_ISDIR(st.st_mode))
                chown("/lib/harp/scrshot", pw->pw_uid, pw->pw_gid);
            for (int i = 0; i < 4; i++)
                _own_file(cfg[i], pw->pw_uid, pw->pw_gid);
            _own_data(pw->pw_uid, pw->pw_gid);
            primary = 0;
        }
    }
    endpwent();
}

int main(int argc, char *argv[])
{
    if (argc != 1 || _strcmp(argv[0], "kernel") != 0) {
        MSG("\x1b[38;2;255;50;50mInit: kernel-only. Err: INVALID_SIGN\x1b[0m\n");
        _exit_proc(1);
    }

    _secure_system();

    signal(SIGTERM, _on_power);
    signal(SIGUSR2, _on_power);

    _bfd = (int)_sc_ret(_syscall3(10, (uint64_t)"/sys/init.run", 0, 0));
    if (_bfd < 0) {
        char why[] = "init: open /sys/init.run failed, errno 000";
        int e = errno, n = sizeof(why) - 2;
        for (int i = 0; i < 3; i++, e /= 10)
            why[n - i] = (char)('0' + e % 10);
        zen_log(why, 2, 0);
        MSG("\x1b[38;2;255;50;50mInit: fatal: /sys/init.run not found\x1b[0m\n");
        _exit_proc(3);
    }

    char line[MAX_LINE];

    while (_readline(line, MAX_LINE) >= 0) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0' || *p == '#') continue;

        if (*p == '!') {
            p++;
            char *cmd = p;
            while (*p && *p != ' ' && *p != '\t') p++;
            if (*p) *p++ = '\0';
            while (*p == ' ' || *p == '\t') p++;
            char *arg = *p ? p : (char *)0;
            if (_strcmp(cmd, "sleep") == 0)
                _handle_sleep(arg);
            else
                MSG("\x1b[38;2;255;165;0mInit: unknown directive\x1b[0m\n");
            continue;
        }

        char *args[MAX_ARGS];
        int narg = _parse_args(p, args, MAX_ARGS);
        if (narg <= 0) continue;

        int pid = zen_spawn(args[0], (char *const *)args);
        if (pid < 0) {
            _puts2("\x1b[38;2;255;50;50mInit: spawn failed: ", args[0]);
            _write(" errno=", 7);
            _putnum(errno);
            _write("\x1b[0m\n", 5);
            continue;
        }

        zen_set_focus(pid);
    }

    _syscall1(13, (uint64_t)(unsigned)_bfd);

    while (!_power_sig) {
        _reap();
        zen_sleep_ms(100);
    }
    _power_down(_power_sig == SIGTERM);

    _exit_proc(0);
    return 0;
}
