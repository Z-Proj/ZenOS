#include <dirent.h>
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <zauth.h>

#ifdef ZAUTH_FOCUS
#include "userlib.h"
#define FOCUS(p) zen_set_focus(p)
#else
#define FOCUS(p) ((void)(p))
#endif

#define HARP_EXIT_LOGOUT 42
#define SYS_PATH "/bin:/usr/bin"
#define DB_MAX 65536

extern char **environ;
static const char *prog;

__attribute__((noreturn)) static int die(const char *msg)
{
    fprintf(stderr, "%s: %s\n", prog, msg);
    exit(1);
}

static char *db_load(const char *path)
{
    static char buf[4][DB_MAX];
    static int slot;
    char *b = buf[slot++ % 4];
    int fd = open(path, O_RDONLY);
    size_t len = 0;
    ssize_t n;
    if (fd < 0)
        die("cannot read account database");
    while ((n = read(fd, b + len, DB_MAX - 1 - len)) > 0)
        len += (size_t)n;
    close(fd);
    if (n < 0 || len >= DB_MAX - 1)
        die("account database unreadable or too large");
    b[len] = '\0';
    return b;
}

static char *db_find(char *db, const char *name)
{
    size_t n = strlen(name);
    while (db && *db)
    {
        if (!strncmp(db, name, n) && db[n] == ':')
            return db;
        db = strchr(db, '\n');
        if (db)
            db++;
    }
    return NULL;
}

static void db_put(const char *path, const char *name, const char *line)
{
    static char out[DB_MAX + 1024];
    char *db = db_load(path), *old = db_find(db, name);
    size_t len = old ? (size_t)(old - db) : strlen(db);
    const char *rest = old ? strchr(old, '\n') : NULL;
    memcpy(out, db, len);
    out[len] = '\0';
    if (len && out[len - 1] != '\n')
        strcat(out, "\n");
    if (line)
    {
        if (strlen(line) > 900)
            die("entry too long");
        strcat(out, line);
        strcat(out, "\n");
    }
    if (rest)
        strcat(out, rest + 1);
    if (strlen(out) >= DB_MAX - 1)
        die("account database full");
    char tmp[64];
    mode_t mode = strcmp(path, "/etc/shadow") ? 0644 : 0600;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0600);
    size_t n = strlen(out);
    if (fd < 0 || chmod(tmp, mode) || write(fd, out, n) != (ssize_t)n)
        die("cannot write account database");
    fsync(fd);
    close(fd);
    if (rename(tmp, path))
        die("cannot replace account database");
}

static void db_lock(void)
{
    int fd = open("/etc/.pwd.lock", O_WRONLY | O_CREAT, 0600);
    if (fd < 0 || flock(fd, LOCK_EX))
        die("cannot lock account database");
    fcntl(fd, F_SETFD, FD_CLOEXEC);
}

static int verify(const char *user, const char *pass)
{
    char *l = db_find(db_load("/etc/shadow"), user);
    char want[Z_HASH_LEN], got[Z_HASH_LEN];
    if (!l)
        return 0;
    l = strchr(l, ':') + 1;
    size_t n = strcspn(l, ":\n");
    if (n >= sizeof(want) || strncmp(l, "$5$", 3))
        return 0;
    memcpy(want, l, n);
    want[n] = '\0';
    if (z_crypt(pass, want, got) || strlen(got) != n)
        return 0;
    unsigned diff = 0;
    for (size_t i = 0; i < n; i++)
        diff |= (unsigned)(got[i] ^ want[i]);
    return !diff;
}

static int ask_verify(const char *user, const char *prompt)
{
    char pass[256];
    if (z_readline(prompt, pass, sizeof(pass), 1))
        return -1;
    int ok = verify(user, pass);
    memset(pass, 0, sizeof(pass));
    if (!ok)
        sleep(2);
    return ok;
}

static void read_hash(char h[Z_HASH_LEN])
{
    char a[256], b[256];
    if (z_readline("New password: ", a, sizeof(a), 1) || z_readline("Retype password: ", b, sizeof(b), 1))
        die("aborted");
    if (!*a || strcmp(a, b))
        die("passwords empty or different");
    if (z_hash_new(a, h))
        die("cannot hash password");
    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
}

static void store_password(const char *user, const char *h)
{
    char line[256];
    snprintf(line, sizeof(line), "%s:%s:0:0:99999:7:::", user, h);
    db_put("/etc/shadow", user, line);
}

static int in_wheel(const struct passwd *pw)
{
    struct group *g = getgrnam("wheel");
    if (!g)
        return 0;
    if (g->gr_gid == pw->pw_gid)
        return 1;
    for (char **m = g->gr_mem; *m; m++)
        if (!strcmp(*m, pw->pw_name))
            return 1;
    return 0;
}

static void become(const struct passwd *pw)
{
    if (initgroups(pw->pw_name, pw->pw_gid) || setgid(pw->pw_gid) || setuid(pw->pw_uid))
        die("cannot switch user");
}

static void set_env(const struct passwd *pw)
{
    setenv("HOME", pw->pw_dir, 1);
    setenv("USER", pw->pw_name, 1);
    setenv("LOGNAME", pw->pw_name, 1);
    setenv("SHELL", pw->pw_shell, 1);
    setenv("PATH", SYS_PATH, 1);
}

static void clean_env(void)
{
    static const char *keep[] = {"TERM", "COLORTERM", "LANG", "LC_ALL", "DISPLAY", "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR"};
    char *val[7];
    for (int i = 0; i < 7; i++)
    {
        char *v = getenv(keep[i]);
        val[i] = v ? strdup(v) : NULL;
    }
    static char *empty[] = {NULL};
    environ = empty;
    for (int i = 0; i < 7; i++)
        if (val[i])
            setenv(keep[i], val[i], 1);
}

static pid_t start(char *path)
{
    pid_t p = fork();
    if (!p)
    {
        char *av[] = {path, NULL};
        execv(path, av);
        perror(path);
        _exit(127);
    }
    if (p > 0)
        FOCUS(p);
    return p;
}

static void session(const struct passwd *pw, int argc, char **argv)
{
    become(pw);
    set_env(pw);
    if (chdir(pw->pw_dir))
        chdir("/");
    if (argc < 2)
    {
        execl(pw->pw_shell, pw->pw_shell, "-l", (char *)NULL);
        die("cannot start shell");
    }
    pid_t main_pid = start(argv[1]);
    pid_t extra[8];
    int n = 0;
    for (int i = 2; i < argc && n < 8; i++)
        extra[n++] = start(argv[i]);
    int st = 0;
    if (main_pid > 0 && waitpid(main_pid, &st, 0) != main_pid)
        st = 0;
    while (n--)
        if (extra[n] > 0)
            kill(extra[n], SIGTERM);
    if (WIFEXITED(st) && WEXITSTATUS(st) == HARP_EXIT_LOGOUT)
    {
        unsetenv("HARP_UNLOCKED");
        FOCUS(getpid());
        tcflush(0, TCIFLUSH);
        fputs("\033[2J\033[H", stdout);
        fflush(stdout);
        execl(pw->pw_shell, pw->pw_shell, "-l", (char *)NULL);
        die("cannot start shell");
    }
    _exit(0);
}

static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static int do_checkpass(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    if (geteuid() && seteuid(0))
        die("not installed setuid root");
    if (getuid())
    {
        struct passwd *me = getpwuid(getuid());
        if (!me || strcmp(me->pw_name, argv[1]))
            return 1;
    }
    return ask_verify(argv[1], "") != 1;
}

static int greet(char *harp, char *user, size_t n)
{
    int fd[2], st = 0;
    if (pipe(fd))
        return 0;
    pid_t p = fork();
    if (!p)
    {
        char num[12];
        close(fd[0]);
        snprintf(num, sizeof(num), "%d", fd[1]);
        execl(harp, harp, "--greet", num, (char *)NULL);
        _exit(127);
    }
    close(fd[1]);
    if (p > 0)
        FOCUS(p);
    ssize_t r = p > 0 ? read(fd[0], user, n - 1) : -1;
    close(fd[0]);
    if (p > 0)
        waitpid(p, &st, 0);
    FOCUS(getpid());
    if (r <= 0 || !WIFEXITED(st) || WEXITSTATUS(st))
        return 0;
    user[r] = '\0';
    return 1;
}

static void own_input(uid_t uid, gid_t gid)
{
    static const char *nodes[] = {"/dev/input/event0", "/dev/input/event1", "/dev/input/mice"};
    for (int i = 0; i < 3; i++)
        if (chown(nodes[i], uid, gid))
            perror(nodes[i]);
}

static int do_login(int argc, char **argv)
{
    if (getuid())
        die("must be started by root");
    for (;;)
    {
        char user[64];
        FOCUS(getpid());
        tcflush(0, TCIFLUSH);
        int graphical = argc > 1 && !strcmp(base_name(argv[1]), "harp") && greet(argv[1], user, sizeof(user));
        if (graphical)
            setenv("HARP_UNLOCKED", "1", 1);
        else
        {
            unsetenv("HARP_UNLOCKED");
            if (z_readline("\nZenOS login: ", user, sizeof(user), 0))
            {
                sleep(1);
                continue;
            }
            if (!*user)
                continue;
            if (ask_verify(user, "Password: ") != 1)
            {
                puts("Login incorrect");
                continue;
            }
        }
        struct passwd *pw = getpwnam(user);
        if (!pw)
            continue;
        own_input(pw->pw_uid, pw->pw_gid);
        pid_t p = fork();
        if (!p)
            session(pw, argc, argv);
        if (p > 0)
            waitpid(p, NULL, 0);
        own_input(0, 0);
    }
}

static int do_sudo(int argc, char **argv)
{
    const char *target = "root";
    int i = 1, login = 0, shell = 0, piped = 0;
    const char *admin = NULL;
    for (; i < argc && argv[i][0] == '-'; i++)
    {
        if (!strcmp(argv[i], "--"))
        {
            i++;
            break;
        }
        if (!strcmp(argv[i], "-u") && i + 1 < argc)
            target = argv[++i];
        else if (!strcmp(argv[i], "-S"))
            piped = 1;
        else if (!strcmp(argv[i], "-A") && i + 1 < argc)
            admin = argv[++i];
        else if (!strcmp(argv[i], "-i"))
            login = 1;
        else if (!strcmp(argv[i], "-s"))
            shell = 1;
        else
            die("usage: [-u user] [-i|-s] [--] command [args]");
    }
    if (i == argc && !login && !shell)
        die("usage: [-u user] [-i|-s] [--] command [args]");
    if (geteuid() && seteuid(0))
        die("not installed setuid root");
    uid_t ruid = getuid();
    struct passwd *pw = getpwuid(ruid);
    if (!pw)
        die("unknown user");
    char *who = strdup(pw->pw_name);
    if (ruid)
    {
        const struct passwd *auth = admin ? getpwnam(admin) : getpwnam(who);
        if (!auth || !in_wheel(auth))
            die("not a member of the wheel group");
        char *auth_name = strdup(auth->pw_name);
        char prompt[96];
        snprintf(prompt, sizeof(prompt), "[%s] password for %s: ", prog, auth_name);
        if (piped)
            prompt[0] = '\0';
        int tries = 3;
        for (;;)
        {
            int ok = ask_verify(auth_name, prompt);
            if (ok == 1)
                break;
            if (piped)
                exit(77);
            if (ok < 0 || !--tries)
                die("authentication failed");
            fputs("Sorry, try again.\n", stderr);
        }
    }
    pw = getpwnam(target);
    if (!pw)
        die("unknown target user");
    char uid[16];
    snprintf(uid, sizeof(uid), "%u", (unsigned)ruid);
    clean_env();
    set_env(pw);
    setenv("SUDO_USER", who, 1);
    setenv("SUDO_UID", uid, 1);
    become(pw);
    if (login && chdir(pw->pw_dir))
        chdir("/");
    if (i == argc)
        execl(pw->pw_shell, pw->pw_shell, login ? "-l" : (char *)NULL, (char *)NULL);
    else
        execvp(argv[i], argv + i);
    perror(i == argc ? pw->pw_shell : argv[i]);
    return 127;
}

static int do_su(int argc, char **argv)
{
    int i = 1, login = i < argc && (!strcmp(argv[i], "-") || !strcmp(argv[i], "-l"));
    i += login;
    const char *target = i < argc ? argv[i] : "root";
    if (geteuid() && seteuid(0))
        die("not installed setuid root");
    if (getuid() && ask_verify(target, "Password: ") != 1)
        die("authentication failed");
    struct passwd *pw = getpwnam(target);
    if (!pw)
        die("unknown user");
    clean_env();
    set_env(pw);
    become(pw);
    if (login && chdir(pw->pw_dir))
        chdir("/");
    execl(pw->pw_shell, pw->pw_shell, login ? "-l" : (char *)NULL, (char *)NULL);
    die("cannot start shell");
    return 1;
}

static int do_passwd(int argc, char **argv)
{
    uid_t ruid = getuid();
    struct passwd *pw = argc > 1 ? getpwnam(argv[1]) : getpwuid(ruid);
    if (!pw)
        die("unknown user");
    char *name = strdup(pw->pw_name);
    if (ruid && pw->pw_uid != ruid)
        die("permission denied");
    if (geteuid() && seteuid(0))
        die("not installed setuid root");
    if (ruid && ask_verify(name, "Current password: ") != 1)
        die("authentication failed");
    char h[Z_HASH_LEN];
    read_hash(h);
    db_lock();
    if (!getpwnam(name))
        die("unknown user");
    store_password(name, h);
    return 0;
}

static void set_member(const char *group, const char *user, int add)
{
    struct group *g = getgrnam(group);
    if (!g)
        die("unknown group");
    char line[1024];
    size_t n = (size_t)snprintf(line, sizeof(line), "%s:x:%u:", g->gr_name, (unsigned)g->gr_gid);
    int first = 1, found = 0;
    for (char **m = g->gr_mem; *m && n < sizeof(line); m++)
    {
        if (!strcmp(*m, user))
        {
            found = 1;
            if (!add)
                continue;
        }
        n += (size_t)snprintf(line + n, sizeof(line) - n, "%s%s", first ? "" : ",", *m);
        first = 0;
    }
    if (add && !found && n < sizeof(line))
        n += (size_t)snprintf(line + n, sizeof(line) - n, "%s%s", first ? "" : ",", user);
    if (n >= sizeof(line))
        die("group entry too long");
    if (add || found)
        db_put("/etc/group", group, line);
}

static int id_owns_home(unsigned id)
{
    DIR *d = opendir("/home");
    struct dirent *e;
    int used = 0;
    while (d && !used && (e = readdir(d)))
    {
        char path[288];
        struct stat st;
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof(path), "/home/%s", e->d_name);
        used = !lstat(path, &st) && (st.st_uid == id || st.st_gid == id);
    }
    if (d)
        closedir(d);
    return used;
}

static unsigned free_id(void)
{
    unsigned id = 1000;
    while (getpwuid(id) || getgrgid(id) || id_owns_home(id))
        id++;
    return id;
}

static void need_root(void)
{
    if (getuid())
        die("permission denied (use sudo)");
}

static int do_useradd(int argc, char **argv)
{
    need_root();
    const char *extra = NULL, *name;
    int i = 1;
    if (i + 1 < argc && !strcmp(argv[i], "-G"))
        extra = argv[i + 1], i += 2;
    if (i + 1 != argc || !z_valid_name(name = argv[i]))
        die("usage: useradd [-G group,group] name");
    if (getpwnam(name) || getgrnam(name))
        die("name already exists");
    char *list = extra ? strdup(extra) : NULL;
    if (extra)
    {
        char *check = strdup(extra);
        for (char *g = strtok(check, ","); g; g = strtok(NULL, ","))
            if (!getgrnam(g))
                die("unknown group");
        free(check);
    }
    char h[Z_HASH_LEN];
    read_hash(h);
    db_lock();
    if (getpwnam(name) || getgrnam(name))
        die("name already exists");
    char line[256], home[64];
    snprintf(home, sizeof(home), "/home/%s", name);
    struct stat st;
    if (!lstat(home, &st))
        die("home directory already exists, move it first");
    unsigned id = free_id();
    snprintf(line, sizeof(line), "%s:x:%u:", name, id);
    db_put("/etc/group", name, line);
    snprintf(line, sizeof(line), "%s:x:%u:%u::%s:/bin/sh", name, id, id, home);
    db_put("/etc/passwd", name, line);
    store_password(name, h);
    for (char *g = list ? strtok(list, ",") : NULL; g; g = strtok(NULL, ","))
    {
        char *copy = strdup(g);
        set_member(copy, name, 1);
        free(copy);
    }
    mkdir("/home", 0755);
    if (mkdir(home, 0750) && errno != EEXIST)
        die("cannot create home directory");
    chmod(home, 0750);
    chown(home, id, id);
    return 0;
}

static void keep_an_admin(const char *user)
{
    struct group *g = getgrnam("wheel");
    if (g && g->gr_mem[0] && !g->gr_mem[1] && !strcmp(g->gr_mem[0], user))
        die("cannot remove the last administrator");
}

static int do_userdel(int argc, char **argv)
{
    need_root();
    if (argc != 2)
        die("usage: userdel name");
    db_lock();
    struct passwd *pw = getpwnam(argv[1]);
    if (!pw || !pw->pw_uid)
        die("unknown or protected user");
    const char *caller = getenv("SUDO_USER");
    if (caller && !strcmp(caller, argv[1]))
        die("cannot delete the account in use");
    keep_an_admin(argv[1]);
    static char names[64][32];
    int n = 0;
    struct group *g;
    setgrent();
    while (n < 64 && (g = getgrent()))
        for (char **m = g->gr_mem; *m; m++)
            if (!strcmp(*m, argv[1]))
            {
                snprintf(names[n++], 32, "%s", g->gr_name);
                break;
            }
    endgrent();
    while (n--)
        set_member(names[n], argv[1], 0);
    db_put("/etc/shadow", argv[1], NULL);
    db_put("/etc/passwd", argv[1], NULL);
    char home[64], kept[96];
    unsigned id = (unsigned)pw->pw_uid;
    snprintf(home, sizeof(home), "/home/%s", argv[1]);
    snprintf(kept, sizeof(kept), "/home/%s.deleted-%u", argv[1], id);
    db_put("/etc/group", argv[1], NULL);
    if (!rename(home, kept))
        printf("home directory kept as %s\n", kept);
    return 0;
}

static int do_usermod(int argc, char **argv)
{
    need_root();
    db_lock();
    if (argc != 4 || (strcmp(argv[1], "-aG") && strcmp(argv[1], "-rG")) || !getpwnam(argv[3]))
        die("usage: usermod -aG|-rG group user");
    int add = argv[1][1] == 'a';
    if (!add && !strcmp(argv[2], "wheel"))
        keep_an_admin(argv[3]);
    set_member(argv[2], argv[3], add);
    return 0;
}

static int do_groupadd(int argc, char **argv)
{
    need_root();
    db_lock();
    if (argc != 2 || !z_valid_name(argv[1]) || getgrnam(argv[1]))
        die("usage: groupadd newname");
    char line[64];
    snprintf(line, sizeof(line), "%s:x:%u:", argv[1], free_id());
    db_put("/etc/group", argv[1], line);
    return 0;
}

static int do_groupdel(int argc, char **argv)
{
    need_root();
    db_lock();
    struct group *g = argc == 2 ? getgrnam(argv[1]) : NULL;
    if (!g || !g->gr_gid || !strcmp(argv[1], "wheel"))
        die("unknown or protected group");
    gid_t gid = g->gr_gid;
    struct passwd *pw;
    setpwent();
    while ((pw = getpwent()))
        if (pw->pw_gid == gid)
            die("group is a user's primary group");
    endpwent();
    db_put("/etc/group", argv[1], NULL);
    return 0;
}

int main(int argc, char **argv)
{
    static const struct
    {
        const char *name;
        int (*fn)(int, char **);
    } cmds[] = {{"login", do_login}, {"checkpass", do_checkpass}, {"sudo", do_sudo}, {"pls", do_sudo}, {"su", do_su}, {"passwd", do_passwd},
                {"useradd", do_useradd}, {"userdel", do_userdel}, {"usermod", do_usermod},
                {"groupadd", do_groupadd}, {"groupdel", do_groupdel}};
    int fd;
    do
        fd = open("/dev/null", O_RDWR);
    while (fd >= 0 && fd < 3);
    if (fd >= 3)
        close(fd);
    umask(022);
    const char *slash = argc ? strrchr(argv[0], '/') : NULL;
    prog = argc ? (slash ? slash + 1 : argv[0]) : "";
    for (size_t i = 0; i < sizeof(cmds) / sizeof(*cmds); i++)
        if (!strcmp(prog, cmds[i].name))
            return cmds[i].fn(argc, argv);
    prog = "zauth";
    return die("unknown applet");
}
